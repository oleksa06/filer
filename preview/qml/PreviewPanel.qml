import QtQuick

// The preview itself: a bar with the name and one of the viewers. It knows the
// size it would like to have; whoever shows it decides where.
Rectangle {
    id: root
    required property PreviewLoader loader
    property int maxWidth: Theme.windowWidth
    property int maxHeight: Theme.windowHeight
    property bool active: true
    signal closeWanted()
    signal openWanted()
    signal extractWanted()
    property bool extractable: true  // there is somewhere to put it

    // ---- editing a text
    property bool changeable: true   // files may be changed here
    property bool editing: false
    readonly property bool modified: editing && view.item !== null && view.item.modified === true
    readonly property bool saving: draft.saving
    property bool savedOnce: false
    property var place: ({ line: 0, column: 0, top: 0 })
    signal saved()
    signal changedOnDisk(gone: bool)
    signal unfit()
    signal failed(why: string)
    readonly property bool canEdit: changeable && !editing && loader.editable

    function edit() {
        if (!canEdit) return
        place = view.item && view.item.place ? view.item.place() : { line: 0, column: 0, top: 0 }
        draft.open(loader.path)
    }
    // The other version instead of what was typed.
    function editAgain() {
        editing = false
        draft.open(loader.path)
    }
    function save(force, utf8) { if (editing) draft.save(!!force, !!utf8) }
    function stopEditing() {
        if (!editing) return
        place = { line: 0, column: 0, top: view.item && view.item.firstLine ? view.item.firstLine() : 0 }
        editing = savedOnce = false
        draft.close()
        loader.reload()
    }
    function takeFocus() { if (editing && view.item) view.item.takeFocus() }
    TextDraft {
        id: draft
        onOpened: { root.editing = true; root.takeFocus() }
        onRefused: (why) => root.failed(why)
        onSaved: { root.savedOnce = true; root.saved() }
        onChanged: (gone) => root.changedOnDisk(gone)
        onUnfit: root.unfit()
        onFailed: (why) => root.failed(why)
    }
    Connections {
        target: root.loader
        function onPathChanged() {
            if (!root.editing) draft.close()  // it was still being opened
            root.place = { line: 0, column: 0, top: 0 }
            if (view.item && "startLine" in view.item) view.item.startLine = 0
        }
    }

    readonly property int inset: loader.kind === PreviewLoader.Image || loader.video ? Theme.gapXs : 0
    readonly property size wanted: {
        // Pictures keep clear of the rounded corners.
        const room = Qt.size(maxWidth - 2 * inset, maxHeight - Theme.previewBar - inset)
        const fit = (w, h) => {
            const k = Math.min(1, room.width / w, room.height / h)
            return Qt.size(Math.max(Theme.previewMinWidth, Math.round(w * k)) + 2 * inset,
                           Math.max(Theme.previewMinHeight, Math.round(h * k)) + inset)
        }
        if (editing) return Qt.size(Math.min(room.width, Theme.previewPage), Math.min(room.height, Math.max(Theme.previewEditHeight, loader.lines.rowCount() * Theme.monoLine + 2 * Theme.gapL)))
        switch (loader.kind) {
        case PreviewLoader.Image: {
            // Looking closer, the panel grows with the picture as far as it can.
            const shown = view.item && view.item.shown ? view.item.shown : loader.imageSize
            return view.item && view.item.zoom > 1
                   ? Qt.size(Math.max(Theme.previewMinWidth, Math.min(room.width, Math.round(shown.width))) + 2 * inset,
                             Math.max(Theme.previewMinHeight, Math.min(room.height, Math.round(shown.height))) + inset)
                   : fit(loader.imageSize.width, loader.imageSize.height)
        }
        case PreviewLoader.Pdf: return Qt.size(Math.min(room.width, Theme.previewPage * (view.item && view.item.zoom ? view.item.zoom : 1)), room.height)
        case PreviewLoader.Text: {
            const lines = loader.lines.rowCount() * Theme.monoLine + 2 * Theme.gapL
            return Qt.size(Math.min(room.width, Theme.previewPage),
                           Math.min(room.height, Math.max(Theme.previewMinHeight, lines)))
        }
        case PreviewLoader.Archive:
            return Qt.size(Math.min(room.width, Theme.previewArchive),
                           Math.min(room.height, Math.max(Theme.previewMinHeight, view.item && view.item.rows ? view.item.rows * Theme.compactRow + Theme.gapS : 0)))
        case PreviewLoader.Media: {
            if (!loader.video) return Qt.size(Math.min(room.width, Theme.previewCard), Theme.previewMinHeight)
            const s = view.item && view.item.natural && view.item.natural.width > 0 ? view.item.natural : Theme.previewVideo
            return fit(s.width, s.height + Theme.control + 2 * Theme.gapS)
        }
        default: return Qt.size(Math.min(room.width, Theme.previewCard), Theme.previewCardHeight)
        }
    }
    implicitWidth: Math.min(maxWidth, wanted.width)
    implicitHeight: Math.min(maxHeight, wanted.height + Theme.previewBar)

    // What only some of the viewers want to know.
    readonly property size viewRoom: Qt.size(maxWidth - 2 * inset, maxHeight - Theme.previewBar - inset)
    onViewRoomChanged: inform()
    onActiveChanged: inform()
    function inform() {
        const item = view.item
        if (item && "room" in item) item.room = viewRoom
        if (item && "active" in item) item.active = active
    }

    function zoomBy(steps) { if (view.item && view.item.zoomBy) view.item.zoomBy(steps) }
    function zoomFit() { if (view.item && view.item.zoomFit) view.item.zoomFit() }
    function copy() { if (view.item && view.item.copy) view.item.copy() }
    function selectAll() { if (view.item && view.item.selectAll) view.item.selectAll() }
    function scrollPage(step) { if (view.item && view.item.scrollPage) view.item.scrollPage(step) }

    radius: Theme.radiusL
    color: Theme.raised
    border { width: Theme.hairline; color: Theme.line }

    MouseArea { anchors.fill: parent }  // clicks stay here

    Item {
        id: bar
        width: parent.width
        height: Theme.previewBar
        IconButton {
            id: close
            anchors { left: parent.left; leftMargin: Theme.gapXs + Theme.gapXs / 2; verticalCenter: parent.verticalCenter }
            icon: "close"
            label: qsTr("Close")
            onClicked: root.closeWanted()
        }
        Row {
            anchors.centerIn: parent
            spacing: Theme.gapS
            readonly property real room: bar.width - 2 * (Math.max(close.width, open.width + tool.width) + Theme.gapL)
            Text {
                id: name
                width: Math.min(implicitWidth, parent.room - (more.visible ? more.width + parent.spacing : 0))
                text: root.loader.name
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                color: Theme.text
                font { family: Theme.font; pixelSize: Theme.fontBody; weight: Font.DemiBold }
            }
            Text {
                id: more
                visible: text && root.loader.kind !== PreviewLoader.Folder && root.width > Theme.previewCard
                text: !root.editing ? root.loader.details : root.saving ? qsTr("Saving…") : root.modified ? qsTr("Edited") : root.savedOnce ? qsTr("Saved") : ""
                color: Theme.muted
                font { family: Theme.font; pixelSize: Theme.fontBody }
            }
        }
        Row {
            id: tool
            anchors { right: open.left; verticalCenter: parent.verticalCenter }
            IconButton {
                objectName: "editButton"
                visible: root.canEdit
                icon: "pencil"
                label: qsTr("Edit (F4)")
                onClicked: root.edit()
            }
            IconButton {
                objectName: "saveButton"
                visible: root.editing
                enabled: root.modified && !root.saving
                opacity: enabled ? 1 : Theme.disabled
                icon: "save"
                label: qsTr("Save (Ctrl+S)")
                onClicked: { root.save(); root.takeFocus() }
            }
            IconButton {
                objectName: "extractButton"
                visible: root.extractable && (root.loader.kind === PreviewLoader.Archive || root.loader.locked)
                icon: "extract"
                label: qsTr("Extract")
                onClicked: root.extractWanted()
            }
        }
        IconButton {
            id: open
            anchors { right: parent.right; rightMargin: Theme.gapXs + Theme.gapXs / 2; verticalCenter: parent.verticalCenter }
            icon: "open"
            label: qsTr("Open")
            onClicked: root.openWanted()
        }
    }
    Loader {
        id: view
        anchors { fill: parent; topMargin: Theme.previewBar; margins: Math.max(root.inset, Theme.hairline) }
        // By address, so that the video part is not even read until a video comes.
        readonly property string file: {
            if (root.editing) return "TextEditor.qml"
            switch (root.loader.kind) {
            case PreviewLoader.None: return ""
            case PreviewLoader.Image: return "ImageView.qml"
            case PreviewLoader.Pdf: return "PdfView.qml"
            case PreviewLoader.Media: return "MediaView.qml"
            case PreviewLoader.Text: return "TextView.qml"
            case PreviewLoader.Archive: return "ArchiveView.qml"
            default: return "InfoView.qml"
            }
        }
        onLoaded: root.inform()
        onFileChanged: {
            if (!file) setSource("")
            else if (root.editing) setSource(file, { draft: draft, startLine: root.place.line, startColumn: root.place.column, topLine: root.place.top })
            else if (file === "TextView.qml") setSource(file, { loader: root.loader, startLine: root.place.top })
            else setSource(file, { loader: root.loader })
        }
    }
}
