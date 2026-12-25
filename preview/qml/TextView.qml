pragma ComponentBehavior: Bound
import QtQuick

// Lines instead of one text object: only what is on screen gets laid out, so a
// selection across lines is kept here and each line paints its part.
Item {
    id: root
    required property PreviewLoader loader
    readonly property TextLines lines: loader.lines
    property point anchor: Qt.point(0, 0)   // x: position in the line, y: line
    property point cursor: Qt.point(0, 0)
    readonly property bool forward: anchor.y < cursor.y || (anchor.y === cursor.y && anchor.x <= cursor.x)
    readonly property point first: forward ? anchor : cursor
    readonly property point last: forward ? cursor : anchor

    function scrollPage(step) { scrollBy(step * view.height * Theme.pageScroll) }
    function scrollBy(delta) {
        const max = view.originY + Math.max(0, view.contentHeight + view.bottomMargin - view.height)
        view.contentY = Math.max(view.originY, Math.min(max, view.contentY + delta))
    }
    // Where editing begins, and where it left off.
    function place() {
        const top = Math.max(0, view.indexAt(1, view.contentY + 1))
        const seen = cursor.y >= top && cursor.y <= Math.max(top, view.indexAt(1, view.contentY + view.height - 1))
        const at = seen ? lines.placeOf(cursor.y, cursor.x) : lines.placeOf(top, 0)
        return { line: at.y, column: at.x, top: lines.placeOf(top, 0).y }
    }
    property int startLine: 0
    function showStart() { if (startLine > 0) view.positionViewAtIndex(lines.rowOf(startLine), ListView.Beginning) }
    Component.onCompleted: showStart()
    function copy() { lines.copy(first.y, first.x, last.y, last.x) }
    function selectAll() {
        const end = lines.rowCount() - 1
        anchor = Qt.point(0, 0)
        cursor = Qt.point(lines.length(end), end)
    }
    function positionAt(x, y) {
        const inside = Math.max(0, Math.min(view.height - 1, y))
        let row = view.indexAt(1, view.contentY + inside)
        if (row < 0) {  // below the last line
            row = lines.rowCount() - 1
            return Qt.point(lines.length(row), row)
        }
        const item = view.itemAtIndex(row) as TextEdit
        return Qt.point(item ? item.positionAt(x, view.contentY + inside - item.y) : 0, row)
    }

    Connections {
        target: root.loader
        function onSerialChanged() {
            root.anchor = root.cursor = Qt.point(0, 0)
            root.showStart()  // the same file again, just saved
        }
    }
    ListView {
        id: view
        anchors.fill: parent
        model: root.lines
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        bottomMargin: Theme.gapM
        reuseItems: true
        ScrollThumb.vertical: ScrollThumb { parent: root; z: 1; anchors { right: parent.right; top: parent.top; bottom: parent.bottom } }

        delegate: TextEdit {
            id: line
            required property int index
            required property string display
            readonly property int from: index < root.first.y || index > root.last.y ? 0 : index === root.first.y ? root.first.x : 0
            readonly property int to: index < root.first.y || index > root.last.y ? 0 : index === root.last.y ? root.last.x : length
            function mark() { to > from ? select(from, to) : deselect() }
            onFromChanged: mark()
            onToChanged: mark()
            onTextChanged: mark()

            width: view.width
            leftPadding: Theme.gapL
            rightPadding: Theme.gapL
            text: display
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.Wrap
            readOnly: true
            selectByMouse: false
            activeFocusOnPress: false
            persistentSelection: true
            tabStopDistance: Theme.tabStop
            color: Theme.text
            selectionColor: Theme.accent
            selectedTextColor: Theme.accentInk
            font { family: Theme.mono; pixelSize: Theme.fontBody }
        }
        footer: Text {
            width: view.width
            visible: root.loader.truncated
            height: visible ? implicitHeight : 0
            padding: Theme.gapM
            horizontalAlignment: Text.AlignHCenter
            text: qsTr("Only the first 1 MB is shown")
            color: Theme.muted
            font { family: Theme.font; pixelSize: Theme.fontSmall }
        }
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        cursorShape: Qt.IBeamCursor
        preventStealing: true
        onPressed: (e) => {
            const at = root.positionAt(e.x, e.y)
            if (!(e.modifiers & Qt.ShiftModifier)) root.anchor = at
            root.cursor = at
        }
        onPositionChanged: (e) => root.cursor = root.positionAt(e.x, e.y)
        onDoubleClicked: (e) => {  // a word
            const at = root.positionAt(e.x, e.y)
            const word = root.lines.wordAt(at.y, at.x)
            root.anchor = Qt.point(word.x, at.y)
            root.cursor = Qt.point(word.y, at.y)
        }
    }
    // Dragging past the edge scrolls on.
    Timer {
        running: mouse.pressed && (mouse.mouseY < 0 || mouse.mouseY > root.height)
        interval: Theme.dragScroll
        repeat: true
        onTriggered: {
            root.scrollBy(mouse.mouseY < 0 ? mouse.mouseY : mouse.mouseY - root.height)
            root.cursor = root.positionAt(mouse.mouseX, mouse.mouseY)
        }
    }
}
