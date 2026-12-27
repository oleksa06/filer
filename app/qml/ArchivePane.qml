pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import Filer.Preview

// Reading an archive never changes the folder behind it.
FocusScope {
    id: root
    required property Browser browser
    required property bool available
    readonly property bool opened: archive.opened
    readonly property alias title: archive.title
    readonly property bool narrow: card.width < Theme.hideDateBelow
    property bool finding: false
    signal closed()

    function open(path) {
        archive.open(path)
        takeFocus()
    }
    function takeFocus() {
        if (unlock.opened) return
        if (finding) query.focusInput()
        else rows.forceActiveFocus()
    }
    function find(on) {
        finding = on
        if (!on) query.clear()
        takeFocus()
    }
    function back() {
        if (finding) find(false)
        else if (archive.folder) archive.up()
        else archive.close()
    }
    function activate(row) {
        const before = archive.folder
        archive.activate(row, Operations)
        if (before !== archive.folder) find(false)
    }
    function extract() {
        if (go.enabled) archive.extract(Operations, browser, archive.selected > 0)
    }
    onOpenedChanged: {
        if (!opened) {
            finding = false
            query.clear()
            Operations.releaseCopies()
            closed()
        }
    }

    ArchiveModel {
        id: archive
        objectName: "archiveModel"
        onLocked: (again) => {
            if (again) unlock.refuse(qsTr("This password did not fit, or the archive is damaged"))
            else unlock.ask(title)
        }
        onReady: {
            if (unlock.opened) {
                unlock.succeeded = true
                unlock.close()
            }
            root.takeFocus()
        }
        onProblem: (message) => note.show(message)
    }
    anchors.fill: parent
    opacity: opened ? 1 : 0
    visible: opened || opacity > 0
    enabled: opened
    Behavior on opacity { NumberAnimation { duration: Theme.quick } }
    readonly property bool shortcuts: opened && available && !unlock.opened
    Shortcut { sequence: "Ctrl+W"; enabled: root.shortcuts; onActivated: archive.close() }
    Shortcut { sequence: "Ctrl+F"; enabled: root.shortcuts && !archive.loading; onActivated: root.find(true) }
    Shortcut { sequence: "Ctrl+A"; enabled: root.shortcuts && rows.activeFocus; onActivated: archive.selectAll() }
    Shortcut { sequence: "Ctrl+E"; enabled: root.shortcuts; onActivated: root.extract() }
    Shortcut { sequence: "Alt+Up"; enabled: root.shortcuts; onActivated: root.back() }
    Shortcut { sequence: "F5"; enabled: root.shortcuts; onActivated: { root.find(false); archive.load("") } }
    Keys.onEscapePressed: {
        if (finding) find(false)
        else if (archive.selected) archive.choose(-1, false, false)
        else archive.close()
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.scrim
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onClicked: archive.close()
            onWheel: (event) => event.accepted = true
        }
    }

    component Label: Text {
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Theme.muted
        verticalAlignment: Text.AlignVCenter
        font { family: Theme.font; pixelSize: Theme.fontBody }
    }
    Rectangle {
        id: card
        anchors.centerIn: parent
        width: Math.min(Theme.previewPage, parent.width - 2 * Theme.gapM)
        height: Math.min(Theme.windowHeight - 2 * Theme.toolbarHeight, parent.height - 2 * Theme.gapM)
        radius: Theme.radiusL
        color: Theme.bg
        border { color: Theme.line; width: Theme.hairline }
        Accessible.role: Accessible.Dialog
        Accessible.name: archive.title
        MouseArea {
            anchors.fill: parent
            acceptedButtons: Qt.AllButtons
            onClicked: { archive.choose(-1, false, false); rows.forceActiveFocus() }
        }
        Item {
            id: bar
            anchors { top: parent.top; left: parent.left; right: parent.right; leftMargin: Theme.gapM; rightMargin: Theme.gapM }
            height: Theme.toolbarHeight
            IconButton {
                id: back
                anchors.verticalCenter: parent.verticalCenter
                icon: "back"
                label: qsTr("Back")
                visible: !!archive.folder && !root.finding
                onClicked: root.back()
            }
            Icon {
                id: glyph
                anchors { verticalCenter: parent.verticalCenter; left: parent.left; leftMargin: Theme.gapS }
                visible: !back.visible && !root.finding
                name: "archive"
                color: Theme.accent
            }
            Label {
                anchors { left: back.right; right: findButton.left; margins: Theme.gapS; verticalCenter: parent.verticalCenter }
                visible: !root.finding
                color: Theme.text
                font { pixelSize: Theme.fontTitle; weight: Font.DemiBold }
                text: archive.title + (archive.folder ? "  /  " + archive.folder.split("/").join("  /  ") : "")
                elide: Text.ElideMiddle
            }
            Field {
                id: query
                objectName: "archiveSearch"
                anchors { left: parent.left; right: findButton.left; rightMargin: Theme.gapS; verticalCenter: parent.verticalCenter }
                visible: root.finding
                hint: qsTr("Search in %1").arg(archive.folder || archive.title)
                onTextChanged: archive.search(text)
                onAccepted: rows.forceActiveFocus()
            }
            IconButton {
                id: findButton
                anchors { right: closeButton.left; rightMargin: Theme.gapXs; verticalCenter: parent.verticalCenter }
                icon: root.finding ? "back" : "search"
                label: root.finding ? qsTr("End Search") : qsTr("Search")
                enabled: !archive.loading && !archive.error
                onClicked: root.find(!root.finding)
            }
            IconButton {
                id: closeButton
                anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                icon: "close"
                label: qsTr("Close Archive")
                onClicked: archive.close()
            }
        }
        Item {
            id: headings
            anchors { top: bar.bottom; left: parent.left; right: parent.right; leftMargin: Theme.gapL; rightMargin: Theme.gapL }
            height: Theme.headerHeight
            visible: rows.count > 0
            Label { text: qsTr("Name"); height: parent.height; font.pixelSize: Theme.fontSmall }
            Label {
                anchors.right: parent.right
                width: Theme.columnSize
                text: qsTr("Size")
                height: parent.height
                horizontalAlignment: Text.AlignRight
                font.pixelSize: Theme.fontSmall
            }
            Label {
                anchors { right: parent.right; rightMargin: Theme.columnSize }
                visible: !root.narrow
                width: Theme.columnKind
                text: qsTr("Kind")
                height: parent.height
                font.pixelSize: Theme.fontSmall
            }
        }
        ListView {
            id: rows
            objectName: "archiveRows"
            anchors { left: parent.left; right: parent.right; top: headings.bottom; bottom: foot.top; bottomMargin: Theme.gapS; leftMargin: Theme.gapM; rightMargin: Theme.gapM }
            model: archive
            clip: true
            focus: true
            activeFocusOnTab: true
            boundsBehavior: Flickable.StopAtBounds
            Controls.ScrollBar.vertical: ScrollThumb {}
            keyNavigationEnabled: false
            Keys.onPressed: (e) => {
                let delta = 0
                switch (e.key) {
                case Qt.Key_Up: delta = -1; break
                case Qt.Key_Down: delta = 1; break
                case Qt.Key_Home: delta = -count; break
                case Qt.Key_End: delta = count; break
                case Qt.Key_Backspace:
                case Qt.Key_Left: root.back(); break
                case Qt.Key_Return:
                case Qt.Key_Enter:
                case Qt.Key_Right: if (!e.isAutoRepeat) root.activate(Math.max(0, currentIndex)); break
                case Qt.Key_Space: archive.choose(Math.max(0, currentIndex), true, false); break
                default: return
                }
                e.accepted = true
                if (delta && count) {
                    const start = archive.selected ? currentIndex : -1
                    currentIndex = Math.max(0, Math.min(count - 1, start + delta))
                    archive.choose(currentIndex, false, !!(e.modifiers & Qt.ShiftModifier))
                    positionViewAtIndex(currentIndex, ListView.Contain)
                }
            }
            delegate: Rectangle {
                id: line
                required property int index
                required property string name
                required property string iconName
                required property string where
                required property string kind
                required property string sizeText
                required property bool isDir
                required property bool selected
                width: rows.width
                height: Theme.rowHeight
                radius: Theme.radiusM
                color: selected ? Theme.selected : hand.containsMouse ? Theme.hover : Theme.clear
                Accessible.role: Accessible.ListItem
                Accessible.name: name
                Accessible.selected: selected
                FileIcon {
                    id: picture
                    x: Theme.gapS
                    anchors.verticalCenter: parent.verticalCenter
                    names: line.iconName
                }
                NameLabel {
                    anchors { left: picture.right; leftMargin: Theme.gapS; right: kindText.left; rightMargin: Theme.gapM; verticalCenter: parent.verticalCenter }
                    name: line.name
                    where: line.where
                }
                Label {
                    id: kindText
                    anchors.right: sizeText.left
                    width: root.narrow ? 0 : Theme.columnKind
                    height: parent.height
                    visible: !root.narrow
                    text: line.kind
                }
                Label {
                    id: sizeText
                    anchors { right: parent.right; rightMargin: Theme.gapS }
                    width: Theme.columnSize
                    height: parent.height
                    horizontalAlignment: Text.AlignRight
                    text: line.sizeText
                }
                Icon {
                    anchors { right: parent.right; rightMargin: Theme.gapS; verticalCenter: parent.verticalCenter }
                    visible: line.isDir
                    name: "forward"
                    color: Theme.muted
                }
                MouseArea {
                    id: hand
                    anchors.fill: parent
                    hoverEnabled: true
                    onPressed: (e) => {
                        rows.forceActiveFocus()
                        rows.currentIndex = line.index
                        archive.choose(line.index, !!(e.modifiers & Qt.ControlModifier), !!(e.modifiers & Qt.ShiftModifier))
                    }
                    onDoubleClicked: (e) => { if (!e.modifiers) root.activate(line.index) }
                }
            }
        }
        StateNote {
            anchors.centerIn: parent
            visible: !rows.count
            icon: archive.loading ? "spinner" : archive.error ? "alert" : root.finding ? "search" : "archive"
            spinning: archive.loading
            title: archive.loading ? qsTr("Reading archive…") : archive.error || (root.finding ? qsTr("No matches") : qsTr("No items"))
        }

        Item {
            id: foot
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; leftMargin: Theme.gapL; rightMargin: Theme.gapL; bottomMargin: Theme.gapM }
            height: Theme.control + Theme.statusHeight
            Label {
                anchors { left: parent.left; right: parent.right }
                height: Theme.statusHeight
                font.pixelSize: Theme.fontSmall
                text: archive.more ? qsTr("Only part of this archive is shown") : archive.selected
                      ? qsTr("%1 of %2 selected").arg(archive.selected).arg(rows.count)
                      : rows.count === 1 ? qsTr("1 item") : qsTr("%1 items").arg(rows.count)
            }
            Rectangle {
                anchors { left: parent.left; right: go.left; rightMargin: Theme.gapM; bottom: parent.bottom }
                height: Theme.control
                radius: Theme.radiusM
                color: change.containsMouse ? Theme.hover : Theme.raised
                activeFocusOnTab: true
                border { width: activeFocus ? Theme.focusRing : 0; color: Theme.accent }
                Accessible.role: Accessible.Button
                Accessible.name: qsTr("Extract to Folder")
                Keys.onReturnPressed: archive.chooseDestination()
                Keys.onSpacePressed: archive.chooseDestination()
                Icon { id: destIcon; name: "folder"; x: Theme.gapS; anchors.verticalCenter: parent.verticalCenter }
                Label {
                    anchors { left: destIcon.right; right: arrow.left; margins: Theme.gapS }
                    height: parent.height
                    elide: Text.ElideMiddle
                    color: Theme.text
                    text: archive.destination || qsTr("Choose a folder…")
                }
                Icon { id: arrow; name: "down"; color: Theme.muted; anchors { right: parent.right; rightMargin: Theme.gapS; verticalCenter: parent.verticalCenter } }
                MouseArea { id: change; anchors.fill: parent; hoverEnabled: true; onClicked: archive.chooseDestination() }
            }
            TextButton {
                id: go
                objectName: "archiveExtract"
                anchors { bottom: parent.bottom; right: parent.right }
                strong: true
                enabled: !archive.choosing && !!archive.destination && !archive.loading && !archive.error && (rows.count > 0 || archive.more || !!archive.folder)
                text: archive.selected ? qsTr("Extract Selected") : qsTr("Extract All")
                onClicked: root.extract()
            }
        }
    }
    Toast { id: note }
    Connections {
        target: Operations
        function onNotice(message) { if (root.opened) note.show(message) }
    }
    PasswordPrompt {
        id: unlock
        objectName: "archiveUnlock"
        onAccepted: (text) => archive.load(text)
        property bool succeeded: false
        onOpenedChanged: if (opened) succeeded = false
        onClosed: if (!succeeded) archive.close()
    }
}
