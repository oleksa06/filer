pragma ComponentBehavior: Bound
import QtQuick

// The folder in one of three views, its states and its keys.
FocusScope {
    id: root
    required property Browser browser
    property int mode: 0  // 0 grid, 1 list, 2 compact
    property int iconSize: Theme.iconDefault
    readonly property Item pane: loader.item
    readonly property DirModel files: browser.model

    function move(delta) {
        if (!files.count || !delta) return
        const row = browser.currentRow
        const next = row < 0 ? 0 : row + delta
        if (next < 0 || next >= files.count) {
            // The last line may be shorter than the others.
            if (delta > 1 && row < files.count - 1 && pane.colStep === 1
                    && Math.floor(row / delta) < Math.floor((files.count - 1) / delta))
                select(files.count - 1)
            return
        }
        select(next)
    }
    function page(delta) {
        select(Math.max(0, Math.min(files.count - 1, Math.max(0, browser.currentRow) + delta)))
    }
    function select(row) {
        browser.currentRow = row
        pane.positionViewAtIndex(row, GridView.Contain)
    }

    Keys.onPressed: (e) => {
        if (e.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) return
        e.accepted = true
        switch (e.key) {
        case Qt.Key_Left: move(-pane.colStep); break
        case Qt.Key_Right: move(pane.colStep); break
        case Qt.Key_Up: move(-pane.rowStep); break
        case Qt.Key_Down: move(pane.rowStep); break
        case Qt.Key_PageUp: page(-pane.pageStep); break
        case Qt.Key_PageDown: page(pane.pageStep); break
        case Qt.Key_Home: page(-files.count); break
        case Qt.Key_End: page(files.count); break
        case Qt.Key_Return:
        case Qt.Key_Enter: browser.openRow(browser.currentRow); break
        case Qt.Key_Backspace: browser.up(); break
        default: e.accepted = false
        }
    }

    MouseArea { anchors.fill: parent; onPressed: { root.browser.currentRow = -1; root.forceActiveFocus() } }

    Loader {
        id: loader
        anchors.fill: parent
        focus: true
        sourceComponent: [grid, list, compact][root.mode]
        onLoaded: if (root.browser.currentRow >= 0) root.pane.positionViewAtIndex(root.browser.currentRow, GridView.Center)
    }
    Component { id: grid; GridPane { browser: root.browser; iconSize: root.iconSize; anchors.fill: parent } }
    Component { id: list; ListPane { browser: root.browser } }
    Component { id: compact; CompactPane { browser: root.browser; anchors.fill: parent } }

    // Going up selects the folder we came from: bring it into view.
    Connections {
        target: root.files
        function onRowsReplaced() {
            if (root.browser.currentRow >= 0 && root.pane)
                root.pane.positionViewAtIndex(root.browser.currentRow, GridView.Contain)
        }
    }

    StateNote {
        anchors.centerIn: parent
        visible: root.files.count === 0 && root.files.state !== DirModel.Loading
        readonly property bool failed: root.files.state === DirModel.Failed
        icon: failed ? "lock" : "folder"
        title: failed ? root.files.errorText : qsTr("This folder is empty")
        detail: !failed && root.files.hiddenCount > 0
                ? qsTr("Hidden items: %1. Press Ctrl+H to show them.").arg(root.files.hiddenCount) : ""
    }
    StateNote {
        anchors.centerIn: parent
        visible: root.files.count === 0 && root.files.state === DirModel.Loading && slow.elapsed
        icon: "spinner"
        spinning: true
    }
    Timer {
        id: slow
        property bool elapsed
        interval: Theme.loadingDelay
        running: root.files.state === DirModel.Loading
        onRunningChanged: if (running) elapsed = false
        onTriggered: elapsed = true
    }
}
