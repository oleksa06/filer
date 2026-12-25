import QtQuick
import Filer.Preview

// Grows the preview out of the icon of a file, and back into it.
Item {
    id: root
    required property FolderView view   // the visible tab
    readonly property Browser browser: view ? view.browser : null
    property bool opened: false
    property real progress: opened ? 1 : 0
    property rect from                  // the icon, in our coordinates

    signal unlockWanted(title: string)
    signal unlocked(ok: bool)
    property bool unlocking: false
    function unlock(password) {
        if (!source.locked) return unlocked(true)  // it went away meanwhile
        unlocking = true
        source.unlock(password)
    }
    // ---- editing. Nothing that was typed is given up without a question.
    readonly property alias editing: panel.editing
    readonly property alias modified: panel.modified
    property var next: null  // to be done when the text is saved
    signal asked(question: var)  // for AskPrompt
    function edit() { if (opened) panel.edit() }
    function save() { next = null; panel.save() }
    function takeFocus() { panel.takeFocus() }
    function stopEditing() {
        next = null
        panel.stopEditing()
        released()
        follow()
    }
    signal released()  // the keyboard is free again
    // Does it at once if there is nothing to lose, or else after the answer.
    function finish(then) {
        const go = () => { stopEditing(); if (then) then() }
        if (!editing || !modified && !panel.saving) return go()
        asked({
            title: qsTr("Save the changes to “%1”?").arg(source.name), lines: [qsTr("They are lost otherwise.")],
            action: qsTr("Save"), then: () => { next = go; panel.save() },
            other: qsTr("Don’t Save"), otherThen: go
        })
    }
    function toggle() { opened ? close() : open() }
    function open() {
        if (!browser || browser.currentRow < 0) return
        from = iconRect()
        opened = true
        follow()
    }
    function close() {
        if (!opened) return
        if (editing) return finish(close)
        from = iconRect()
        opened = false
        unlocking = false
    }
    // At once, without waiting for the animation: the disk under the file is ejected.
    function release(dir) {
        if (editing) return
        close()
        if (source.isBelow(dir)) source.path = new ArrayBuffer(0)
    }
    function zoomBy(steps) { panel.zoomBy(steps) }
    function zoomFit() { panel.zoomFit() }
    function copy() { panel.copy() }
    function selectAll() { panel.selectAll() }
    function scrollPage(step) { panel.scrollPage(step) }
    function follow() {
        if (!opened || editing) return  // the file may be gone, the text is not
        if (!browser || browser.currentRow < 0) return close()
        source.path = browser.rowPath(browser.currentRow)
    }
    function iconRect() {
        const icon = view ? view.currentIcon() : null
        if (icon) return icon.mapToItem(root, 0, 0, icon.width, icon.height)
        // Out of sight: shrink towards the middle.
        const w = panel.width * Theme.previewShrink, h = panel.height * Theme.previewShrink
        return Qt.rect((width - w) / 2, (height - h) / 2, w, h)
    }

    onViewChanged: if (!editing) close()
    // The file is let go only when the closing animation is over.
    onProgressChanged: if (progress === 0 && !opened) source.path = new ArrayBuffer(0)
    Behavior on progress { NumberAnimation { duration: Theme.normal; easing.type: Theme.easing } }

    visible: progress > 0
    Connections {
        target: root.browser
        function onCurrentRowChanged() { root.follow() }
        function onLocationChanged() { if (!root.editing) root.close() }
    }
    Connections {
        target: root.browser ? root.browser.model : null
        function onRowsReplaced() { root.follow() }
    }
    PreviewLoader {
        id: source
        onUnlockWanted: root.unlockWanted(name)
        onSerialChanged: if (root.unlocking) { root.unlocking = false; root.unlocked(!locked) }
        bound: Qt.size(panel.maxWidth * Screen.devicePixelRatio, panel.maxHeight * Screen.devicePixelRatio)
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.scrim
        opacity: root.progress
        MouseArea {
            anchors.fill: parent
            enabled: root.opened  // a closing preview must not swallow clicks
            hoverEnabled: enabled
            acceptedButtons: Qt.AllButtons
            onPressed: root.close()
            onWheel: (e) => { e.accepted = true }
        }
    }
    PreviewPanel {
        id: panel
        objectName: "previewPanel"
        loader: source
        active: root.opened
        maxWidth: root.width - 2 * Theme.previewMargin
        maxHeight: root.height - 2 * Theme.previewMargin
        width: implicitWidth
        height: implicitHeight
        // The next file may want another size; the first one gets it at once.
        Behavior on width { enabled: root.progress === 1; NumberAnimation { duration: Theme.normal; easing.type: Theme.easing } }
        Behavior on height { enabled: root.progress === 1; NumberAnimation { duration: Theme.normal; easing.type: Theme.easing } }
        extractable: root.browser !== null && !root.browser.inTrash
        onExtractWanted: { const password = source.password(); root.close(); Operations.extract(root.browser, password) }
        changeable: extractable
        onSaved: { const then = root.next; root.next = null; if (then) then() }
        onFailed: (why) => { root.next = null; root.asked({ title: root.editing ? qsTr("“%1” could not be saved").arg(source.name) : qsTr("“%1” cannot be edited").arg(source.name), lines: [why], action: qsTr("Close"), alone: true }) }
        onUnfit: root.asked({
            title: qsTr("Save “%1” as UTF-8?").arg(source.name),
            lines: [qsTr("Its old encoding has no place for some of the characters. Very old programs may not read the new one.")],
            action: qsTr("Save as UTF-8"), then: () => panel.save(false, true)
        })
        onChangedOnDisk: (gone) => root.asked(gone ? {
            title: qsTr("“%1” no longer exists").arg(source.name), lines: [qsTr("It was moved, renamed or deleted meanwhile.")],
            action: qsTr("Save Anyway"), then: () => panel.save(true)
        } : {
            title: qsTr("“%1” was changed by another program").arg(source.name),
            lines: [qsTr("Only one version can stay: yours, or the one on the disk.")],
            action: qsTr("Keep Mine"), danger: true, then: () => panel.save(true),
            other: qsTr("Load the Other"), otherThen: () => { root.next = null; panel.editAgain() }
        })
        onCloseWanted: root.close()
        onOpenWanted: { const row = root.browser.currentRow; const go = () => { root.close(); root.browser.openRow(row) }; if (root.editing) root.finish(go); else go() }

        readonly property real zoom: {
            const start = Math.min(root.from.width / Math.max(1, width), root.from.height / Math.max(1, height))
            return start + (1 - start) * root.progress
        }
        function along(a, b) { return a + (b - a) * root.progress }
        x: along(root.from.x + root.from.width / 2, root.width / 2) - width / 2
        y: along(root.from.y + root.from.height / 2, root.height / 2) - height / 2
        scale: zoom
        opacity: Math.min(1, root.progress * 2)
    }
}
