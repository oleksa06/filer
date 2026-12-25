pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// The folder in one of three views, its states, menus and keys.
FocusScope {
    id: root
    required property Browser browser
    property int mode: 0  // 0 grid, 1 list, 2 compact
    property int iconSize: Theme.iconDefault
    readonly property var pane: loader.item          // GridPane, ListPane or CompactPane
    readonly property var flick: pane ? pane.flick : null
    readonly property DirModel files: browser.model
    signal tabWanted(int row)
    signal cancelled()   // Esc with nothing left to undo, while choosing
    signal sideWanted()  // the keyboard moves on to the sidebar
    property PreviewOverlay preview: null
    readonly property bool previewing: preview && preview.opened
    function currentIcon() {  // null when it is off screen
        const item = flick ? flick.itemAtIndex(browser.currentRow) : null
        if (!item) return null
        const at = item.iconItem.mapToItem(flick, 0, 0)
        return at.y > -item.iconItem.height && at.y < flick.height && at.x > -item.iconItem.width && at.x < flick.width
               ? item.iconItem : null
    }

    readonly property alias renaming: editor.open
    function takeFocus() {
        editor.finish(true)
        forceActiveFocus()
    }
    function renameCurrent() {
        if (browser.currentRow < 0 || browser.inTrash) return
        flick.positionViewAtIndex(browser.currentRow, GridView.Contain)
        editor.start(browser.currentRow)
    }
    Connections {
        target: root.browser
        function onRevealed() { Qt.callLater(root.restorePlace) }
        function onRenameWanted(row) { Qt.callLater(() => { root.restorePlace(); root.renameCurrent() }) }
    }

    // ---- moving with the keyboard
    property int how: -1  // a Browser.Choice for the key being handled; -1: select one file
    function openSelected() {
        if (Chooser.active && browser.selectedCount > 1) return browser.openSelected()
        if (browser.selectedCount < 2 || !browser.isSelected(browser.currentRow, 0)) return browser.openRow(browser.currentRow)
        const folders = browser.selectedRows().filter((r) => files.data(files.index(r, 0), DirModel.IsDirRole))
        browser.openSelected()
        for (const row of folders) tabWanted(row)
    }
    function move(delta) {
        if (!files.count || !delta) return
        const row = browser.currentRow
        const next = row < 0 ? Math.max(0, browser.lastRow()) : row + delta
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
        if (files.count) select(Math.max(0, Math.min(files.count - 1, Math.max(0, browser.currentRow, browser.lastRow()) + delta)))
    }
    function select(row) {
        if (how < 0 || browser.currentRow < 0) browser.currentRow = row
        else browser.choose(row, how)
        flick.positionViewAtIndex(row, GridView.Contain)
    }

    // ---- keeping the place: the first visible file stays where it is when rows
    // change around it, when the layout changes and when we come back to a folder
    property bool holding: false  // the view moves on its own, not because of the user
    readonly property bool sideways: mode === 2
    function rememberPlace() {
        if (holding || !flick || !files.count || files.state === DirModel.Loading && !flick.moving) return
        const row = flick.indexAt(flick.contentX + 1, flick.contentY + 1)
        const item = row < 0 ? null : flick.itemAtIndex(row)
        if (item) browser.rememberPlace(row, sideways ? flick.contentX - item.x : flick.contentY - item.y)
        else if (flick.contentY <= 0 && flick.contentX <= 0) browser.rememberPlace(0, 0)
    }
    function restorePlace() {
        if (!flick) return
        holding = true
        flick.forceLayout()
        const row = browser.placeRow()
        const offset = browser.placeOffset()
        if (row === 0 && offset === 0) flick.positionViewAtBeginning()
        else if (row >= 0) {
            flick.positionViewAtIndex(row, GridView.Beginning)
            const item = flick.itemAtIndex(row)
            if (item && sideways && offset < item.width) flick.contentX = item.x + offset
            else if (item && !sideways && offset < item.height) flick.contentY = item.y + offset
            flick.returnToBounds()
        }
        editor.place()
        const shown = browser.takeReveal()
        if (shown >= 0) flick.positionViewAtIndex(shown, GridView.Contain)
        holding = false
    }
    Connections {
        target: root.files
        function onRowsAboutToBeReplaced() { root.holding = true }
        function onRowsReplaced() {
            root.restorePlace()
            ++spot.rows
        }
    }
    Connections {
        target: root.flick
        function onContentYChanged() { root.rememberPlace() }
        function onContentXChanged() { root.rememberPlace() }
        function onWidthChanged() { Qt.callLater(root.restorePlace) }
    }
    onIconSizeChanged: restorePlace()

    // ---- keys
    Keys.onPressed: (e) => {
        if (e.key === Qt.Key_Menu || (e.key === Qt.Key_F10 && e.modifiers === Qt.ShiftModifier)) {
            openMenu(browser.currentRow, true)
            e.accepted = true
            return
        }
        if (e.key === Qt.Key_Escape && !previewing && browser.filter) {
            browser.filter = ""
            e.accepted = true
            return
        }
        if (e.modifiers & (Qt.AltModifier | Qt.MetaModifier)) return
        const ctrl = !!(e.modifiers & Qt.ControlModifier), shift = !!(e.modifiers & Qt.ShiftModifier)
        const moves = [Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down, Qt.Key_Home, Qt.Key_End, Qt.Key_PageUp, Qt.Key_PageDown]
        if (ctrl && e.key === Qt.Key_Space) {
            if (browser.currentRow >= 0) browser.choose(browser.currentRow, Browser.Toggle)
            e.accepted = true
            return
        }
        if (ctrl && !moves.includes(e.key)) return
        e.accepted = true
        if (previewing && browser.selectedCount > 1 && !ctrl && !shift) {
            // The preview goes through the selected files only.
            const step = { [Qt.Key_Left]: -1, [Qt.Key_Up]: -1, [Qt.Key_Right]: 1, [Qt.Key_Down]: 1 }[e.key]
            if (step) {
                browser.turn(step)
                flick.positionViewAtIndex(browser.currentRow, GridView.Contain)
                return
            }
        }
        how = !moves.includes(e.key) ? -1 : shift ? (ctrl ? Browser.ExtendMore : Browser.Extend) : ctrl ? Browser.Walk : -1
        handleKey(e)
        how = -1
    }
    function handleKey(e) {
        if (previewing) {
            // In a list, left and right would do nothing; here they turn the files.
            switch (e.key) {
            case Qt.Key_Escape: preview.close(); return
            case Qt.Key_PageUp: preview.scrollPage(-1); return
            case Qt.Key_PageDown: preview.scrollPage(1); return
            case Qt.Key_Left: if (!pane.colStep) { move(-1); return } break
            case Qt.Key_Right: if (!pane.colStep) { move(1); return } break
            }
        }
        switch (e.key) {
        case Qt.Key_Space:
            if (browser.isTyping()) {  // a space inside a name
                const row = browser.typeRow(" ")
                if (row >= 0) { select(row); break }
            }
            if (preview && !e.isAutoRepeat) preview.toggle(); break
        case Qt.Key_Left: move(-pane.colStep); break
        case Qt.Key_Right: move(pane.colStep); break
        case Qt.Key_Up: move(-pane.rowStep); break
        case Qt.Key_Down: move(pane.rowStep); break
        case Qt.Key_PageUp: page(-pane.pageStep); break
        case Qt.Key_PageDown: page(pane.pageStep); break
        case Qt.Key_Home: page(-files.count); break
        case Qt.Key_End: page(files.count); break
        case Qt.Key_Return:
        case Qt.Key_Enter: openSelected(); break
        case Qt.Key_Backspace: if (browser.filter) browser.filter = ""; else browser.up(); break
        case Qt.Key_Escape: if (Chooser.active && !browser.selectedCount) cancelled(); else browser.currentRow = -1; break
        case Qt.Key_Tab:
        case Qt.Key_Backtab: sideWanted(); break
        default: {
            const row = browser.typeRow(e.text)
            if (row >= 0) select(row)
            else e.accepted = false
        }
        }
    }

    // ---- menus
    function openMenu(row, byKey) {
        const menu = row >= 0 ? fileMenu : folderMenu
        if (row >= 0) {
            fileMenu.row = row
            fileMenu.deep = files.data(files.index(row, 0), DirModel.WhereRole) !== ""
            fileMenu.isDir = files.data(files.index(row, 0), DirModel.IsDirRole)
            fileMenu.trashed = browser.inTrash
            fileMenu.many = browser.selectedCount
            fileMenu.packed = !fileMenu.trashed && browser.onlyArchives()
            fileMenu.alike = fileMenu.many < 2 || browser.sameKind()
            apps.clear()
            if (fileMenu.alike) browser.listApps(row)
        }
        if (row < 0) folderMenu.canPaste = Operations.canPaste() && !browser.inTrash
        const item = byKey && row >= 0 ? flick.itemAtIndex(row) : null
        if (item) menu.popup(item, item.width / 2, item.height / 2)
        else if (byKey) menu.popup(root, Theme.gapL, Theme.gapL)
        else menu.popup()
    }
    ListModel { id: apps }
    Connections {
        target: root.browser
        function onAppsListed(row, list) {
            if (row !== fileMenu.row) return
            apps.clear()
            for (const a of list) apps.append({ appId: a.id, appName: a.name, appIcons: a.icon })
        }
    }
    PopupMenu {
        id: fileMenu
        property int row: -1
        property bool isDir
        property int many    // selected files the menu is about
        property bool trashed
        property bool packed  // only archives
        property bool alike  // of one type, so one list of applications fits
        property bool deep  // a search result from another folder
        MenuRow {
            text: fileMenu.many > 1 ? qsTr("Open %1 Items").arg(fileMenu.many) : qsTr("Open")
            glyph: fileMenu.isDir ? "folder" : "document"
            onTriggered: fileMenu.many > 1 ? root.openSelected() : root.browser.openRow(fileMenu.row)
        }
        MenuRow {
            text: qsTr("Open in New Tab"); glyph: "plus"
            visible: fileMenu.isDir && fileMenu.many < 2
            height: visible ? implicitHeight : 0
            onTriggered: root.tabWanted(fileMenu.row)
        }
        MenuRow {
            text: qsTr("Show in Folder"); glyph: "search"
            visible: fileMenu.deep && fileMenu.many < 2
            height: visible ? implicitHeight : 0
            onTriggered: root.browser.showInFolder(fileMenu.row)
        }
        MenuRow {
            text: qsTr("Extract"); glyph: "extract"
            visible: fileMenu.packed
            height: visible ? implicitHeight : 0
            onTriggered: Operations.extract(root.browser)
        }
        MenuRow { text: qsTr("Cut"); glyph: "cut"; keys: "Ctrl+X"; onTriggered: Operations.copy(root.browser, true) }
        MenuRow { text: qsTr("Copy"); glyph: "copy"; keys: "Ctrl+C"; onTriggered: Operations.copy(root.browser) }
        MenuRow {
            text: qsTr("Rename"); glyph: "pencil"; keys: "F2"
            visible: fileMenu.many < 2 && !fileMenu.trashed
            height: visible ? implicitHeight : 0
            onTriggered: Qt.callLater(root.renameCurrent)
        }
        MenuRow {
            text: qsTr("Compress…"); glyph: "archive"
            visible: !fileMenu.trashed
            height: visible ? implicitHeight : 0
            onTriggered: Operations.askPack(root.browser)
        }
        MenuRow {
            text: qsTr("Put Back"); glyph: "undo"
            visible: fileMenu.trashed
            height: visible ? implicitHeight : 0
            onTriggered: Operations.putBack(root.browser)
        }
        MenuRow {
            text: fileMenu.trashed ? qsTr("Delete…") : qsTr("Move to Trash")
            glyph: "trash"; keys: "Del"
            onTriggered: Operations.trash(root.browser)
        }
        MenuRow {
            text: apps.count ? qsTr("Open With") : qsTr("No applications for this type")
            header: true
            visible: fileMenu.alike
            height: visible ? implicitHeight : 0
        }
        Instantiator {
            model: apps
            delegate: MenuRow {
                required property string appId
                required property string appName
                required property string appIcons
                appIcon: appIcons
                text: appName
                onTriggered: fileMenu.many > 1 ? root.browser.openSelected(appId) : root.browser.openRowWith(fileMenu.row, appId)
            }
            onObjectAdded: (i, item) => fileMenu.insertItem(fileMenu.count, item)
            onObjectRemoved: (i, item) => fileMenu.removeItem(item)
        }
    }
    component SortRow: MenuRow {
        required property int key
        readonly property bool on: root.browser.sortKey === key
        glyph: on ? (root.browser.sortDescending ? "down" : "up") : ""
        onTriggered: root.browser.sortBy(key)
    }
    PopupMenu {
        id: folderMenu
        property bool canPaste
        MenuRow {
            text: qsTr("New Folder"); glyph: "folder"; keys: "Ctrl+Shift+N"
            visible: !root.browser.inTrash
            height: visible ? implicitHeight : 0
            onTriggered: Operations.newFolder(root.browser)
        }
        MenuRow {
            text: qsTr("Paste"); glyph: "paste"; keys: "Ctrl+V"
            visible: folderMenu.canPaste
            height: visible ? implicitHeight : 0
            onTriggered: Operations.paste(root.browser)
        }
        MenuRow {
            text: qsTr("Empty Trash…"); glyph: "trash"
            visible: root.browser.inTrash
            height: visible ? implicitHeight : 0
            onTriggered: Operations.emptyTrash(root.browser)
        }
        MenuRow { text: qsTr("Sort By"); header: true }
        SortRow { text: qsTr("Name"); key: Browser.ByName }
        SortRow { text: qsTr("Date Modified"); key: Browser.ByDate }
        SortRow { text: qsTr("Size"); key: Browser.BySize }
        SortRow { text: qsTr("Kind"); key: Browser.ByKind }
        MenuRow { text: qsTr("View"); header: true }
        MenuRow {
            text: qsTr("Show Hidden Files")
            glyph: root.browser.showHidden ? "check" : ""
            onTriggered: root.browser.showHidden = !root.browser.showHidden
        }
    }

    // ---- content
    component FreeSpace: MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onPressed: (e) => {
            rubber.onFile = false
            rubber.modifiers = e.modifiers
            // With Ctrl or Shift the rubber band adds to what is selected.
            if (!(e.modifiers & (Qt.ControlModifier | Qt.ShiftModifier))) root.browser.currentRow = -1
            root.takeFocus()
            if (e.button === Qt.RightButton) root.openMenu(-1, false)
        }
    }
    FreeSpace {}
    RubberBand { id: rubber; anchors.fill: parent; browser: root.browser; pane: root.pane }
    // A view keeps presses to itself, so it gets free space of its own: among its
    // rows, below them, and always covering what is on screen.
    FreeSpace {
        parent: root.flick ? root.flick.contentItem : root
        anchors.fill: undefined
        z: -1
        x: root.flick ? root.flick.contentX : 0
        y: root.flick ? root.flick.contentY : 0
        width: root.flick ? root.flick.width : 0
        height: root.flick ? root.flick.height : 0
    }
    // ---- dragging files out, and dropping them on this folder or one inside it
    Connections {
        target: rubber
        function onDragWanted(row) {
            const item = root.flick.itemAtIndex(row)
            if (!item || !root.browser.isSelected(row, 0)) return
            const icon = item.iconItem, ratio = Screen.devicePixelRatio
            const scale = ratio * Math.min(1, Theme.dragIcon / icon.width)
            const start = (image) => {
                if (!rubber.held) return  // let go in the meantime
                rubber.letGo()
                Operations.drag(root, root.browser, image, ratio, Theme.accent, Theme.accentInk, Theme.fontSmall)
            }
            icon.grabToImage((result) => start(result.image), Qt.size(Math.round(icon.width * scale), Math.round(icon.height * scale)))
        }
    }
    DropSpot {
        id: spot
        objectName: "folderSpot"
        anchors.fill: parent
        browser: root.browser
        // Rows change under a pointer that rests: what is lit up must be what gets the files.
        property int rows: 0
        // The folder under the pointer: its icon or name, as for picking it up.
        readonly property int row: {
            if (rows < 0 || !present || !root.flick) return -1
            const x = at.x - root.flick.x + root.flick.contentX, y = at.y - root.flick.y + root.flick.contentY
            const found = root.flick.indexAt(x, y)
            const item = found < 0 ? null : root.flick.itemAtIndex(found)
            if (!item || !item.isDir) return -1
            const inside = root.flick.contentItem.mapToItem(item.hand, x, y)
            return inside.x >= 0 && inside.x <= item.hand.grip && inside.y >= 0 && inside.y <= item.hand.height ? found : -1
        }
        target: rows >= 0 && row >= 0 ? root.browser.rowPath(row) : root.browser.location
    }
    readonly property int dropRow: spot.over ? spot.row : -1
    // Close to an edge the rows move on.
    FrameAnimation {
        readonly property var f: root.flick
        readonly property real pos: !f ? 0 : root.sideways ? spot.at.x - f.x : spot.at.y - f.y
        readonly property real size: !f ? 0 : root.sideways ? f.width : f.height
        readonly property real beyond: pos < Theme.dragEdge ? pos - Theme.dragEdge : Math.max(0, pos - size + Theme.dragEdge)
        running: spot.present && beyond !== 0
        onTriggered: {
            const step = beyond * Theme.bandScroll * frameTime
            if (root.sideways) f.contentX = Math.max(f.originX, Math.min(f.originX + Math.max(0, f.contentWidth - f.width), f.contentX + step))
            else f.contentY = Math.max(f.originY - f.topMargin, Math.min(Math.max(f.originY - f.topMargin, f.originY + f.contentHeight + f.bottomMargin - f.height), f.contentY + step))
        }
    }
    Rectangle {
        anchors { fill: parent; margins: Theme.gapXs }
        z: 3
        radius: Theme.radiusL
        color: Theme.clear
        border { width: Theme.focusRing; color: Theme.accent }
        opacity: spot.over && spot.row < 0 ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: Theme.quick } }
    }
    Loader {
        id: loader
        anchors.fill: parent
        focus: true
        sourceComponent: [grid, list, compact][root.mode]
        // The old view must not overwrite the place while it is torn down.
        onSourceComponentChanged: root.holding = true
        onLoaded: Qt.callLater(() => {
            root.restorePlace()
            if (root.browser.currentRow >= 0) root.flick.positionViewAtIndex(root.browser.currentRow, GridView.Contain)
        })
    }
    RenameField {
        id: editor
        browser: root.browser
        pane: root.pane
        onFocusFreed: root.forceActiveFocus()
    }
    Component {
        id: grid
        GridPane {
            browser: root.browser; iconSize: root.iconSize; band: rubber; dropRow: root.dropRow
            onMenuWanted: (row) => root.openMenu(row, false)
            onTabWanted: (row) => root.tabWanted(row)
            onFocusWanted: root.takeFocus()
        }
    }
    Component {
        id: list
        ListPane {
            browser: root.browser
            band: rubber; dropRow: root.dropRow
            onMenuWanted: (row) => root.openMenu(row, false)
            onTabWanted: (row) => root.tabWanted(row)
            onFocusWanted: root.takeFocus()
        }
    }
    Component {
        id: compact
        CompactPane {
            browser: root.browser
            band: rubber; dropRow: root.dropRow
            onMenuWanted: (row) => root.openMenu(row, false)
            onTabWanted: (row) => root.tabWanted(row)
            onFocusWanted: root.takeFocus()
        }
    }

    StateNote {
        anchors.centerIn: parent
        visible: root.files.count === 0 && root.files.state !== DirModel.Loading && !root.files.searching
        readonly property bool searched: root.browser.filter !== ""
        readonly property bool failed: root.files.state === DirModel.Failed
        icon: failed ? "alert" : searched ? "search" : "folder"
        title: failed ? root.files.errorText : root.browser.inTrash && !searched ? qsTr("The trash is empty") : searched ? qsTr("Nothing found")
               : Chooser.active ? qsTr("Nothing to choose here") : qsTr("This folder is empty")
        detail: searched && !failed ? (root.browser.showHidden ? "" : qsTr("Hidden files were not searched. Press Ctrl+H to include them."))
                : !failed && root.files.hiddenCount > 0
                ? qsTr("Hidden items: %1. Press Ctrl+H to show them.").arg(root.files.hiddenCount) : ""
    }
    StateNote {
        anchors.centerIn: parent
        visible: root.files.count === 0 && slow.elapsed
        icon: "spinner"
        spinning: true
    }
    Timer {
        id: slow
        property bool elapsed
        interval: Theme.loadingDelay
        readonly property bool wanted: root.files.state === DirModel.Loading || root.files.searching
        onWantedChanged: {
            elapsed = false
            if (wanted) restart()
            else stop()
        }
        onTriggered: elapsed = true
    }
}
