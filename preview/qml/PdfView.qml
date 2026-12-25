pragma ComponentBehavior: Bound
import QtQuick

// Pages under each other. The wheel scrolls, with Ctrl it zooms at the pointer;
// a drag selects where there is text and moves the page where there is none.
ListView {
    id: root
    required property PreviewLoader loader
    property size room: Qt.size(width, height)  // the largest this view may become
    readonly property PdfDocument document: loader.pdf

    property real zoom: 1
    readonly property real pageWidth: Math.round((Math.min(room.width, Theme.previewPage) - 2 * Theme.gapM) * zoom)
    readonly property real pageX: (contentWidth - pageWidth) / 2

    property point anchor: Qt.point(0, 0)       // x: position in the text, y: page
    property point cursor: Qt.point(0, 0)
    readonly property bool forward: anchor.y < cursor.y || (anchor.y === cursor.y && anchor.x <= cursor.x)
    readonly property point first: forward ? anchor : cursor
    readonly property point last: forward ? cursor : anchor

    function scrollPage(step) { moveBy(0, step * height * Theme.pageScroll) }
    function moveBy(dx, dy) {
        const max = originY + Math.max(0, contentHeight + bottomMargin - height)
        contentY = Math.max(originY, Math.min(max, contentY + dy))
        contentX = Math.max(0, Math.min(contentWidth - width, contentX + dx))
    }
    // Where a point of the view is: x and y as parts of the page.
    function place(x, y) {
        let row = indexAt(1, contentY + y)
        if (row < 0) row = indexAt(1, contentY + y + spacing)  // between two pages
        if (row < 0) row = count - 1
        const item = itemAtIndex(row)
        return { page: row, x: (contentX + x - pageX) / pageWidth, y: item ? (contentY + y - item.y) / item.height : 1 }
    }
    // `x`, `y`: the point that stays in place.
    function zoomTo(value, x, y) {
        const next = Math.max(1, Math.min(Theme.zoomPage, value))
        if (next === zoom || count === 0) return
        const at = place(x, y)
        zoom = next
        forceLayout()
        positionViewAtIndex(at.page, ListView.Beginning)
        const item = itemAtIndex(at.page)
        if (item) contentY = item.y
        contentX = 0
        moveBy(pageX + at.x * pageWidth - x, item ? at.y * item.height - y : 0)
    }
    function zoomBy(steps) { zoomTo(zoom * Math.pow(Theme.zoomStep, steps), width / 2, height / 2) }
    function zoomFit() { zoomTo(1, width / 2, height / 2) }

    function positionAt(x, y) {
        const at = place(x, Math.max(0, Math.min(height - 1, y)))
        return Qt.point(document.positionAt(at.page, at.x, at.y), at.page)
    }
    function overText(x, y) {
        const at = place(x, y)
        return document !== null && document.hasTextAt(at.page, at.x, at.y)
    }
    function copy() { if (document) document.copy(first.y, first.x, last.y, last.x) }
    function selectAll() {
        anchor = Qt.point(0, 0)
        cursor = Qt.point(0, count)
    }

    onDocumentChanged: {
        zoom = 1
        contentX = 0
        anchor = cursor = Qt.point(0, 0)
        positionViewAtBeginning()
    }
    // The panel grows to both sides: keep the middle where it is.
    property real widthBefore: 0
    onWidthChanged: {
        if (widthBefore > 0) moveBy((widthBefore - width) / 2, 0)
        widthBefore = width
    }

    model: document
    clip: true
    spacing: Theme.gapM
    bottomMargin: Theme.gapM
    contentWidth: Math.max(width, pageWidth + 2 * Theme.gapM)
    flickableDirection: Flickable.AutoFlickIfNeeded
    boundsBehavior: Flickable.StopAtBounds
    cacheBuffer: Math.max(0, height)
    ScrollThumb.vertical: ScrollThumb { z: 1 }

    // Pages are drawn when they come near the screen and dropped when they leave.
    delegate: Item {
        id: sheet
        required property int index
        required property real ratio
        width: root.contentWidth
        height: Math.round(root.pageWidth * ratio)
        Rectangle {
            id: paper
            x: root.pageX
            width: root.pageWidth
            height: parent.height
            color: Theme.paper
            PdfPage {
                id: page
                anchors.fill: parent
                document: root.document
                page: sheet.index
            }
            Repeater {
                model: sheet.index < root.first.y || sheet.index > root.last.y || !page.textReady ? []
                       : page.marks(sheet.index === root.first.y ? root.first.x : 0,
                                    sheet.index === root.last.y ? root.last.x : -1)
                delegate: Rectangle {
                    required property rect modelData
                    x: modelData.x * paper.width
                    y: modelData.y * paper.height
                    width: modelData.width * paper.width
                    height: modelData.height * paper.height
                    color: Theme.paperMark
                }
            }
        }
    }

    MouseArea {
        id: mouse
        property bool selecting
        property bool overText
        property point grabbed
        parent: root
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        hoverEnabled: true
        preventStealing: true
        cursorShape: pressed ? (selecting ? Qt.IBeamCursor : Qt.ClosedHandCursor)
                             : overText ? Qt.IBeamCursor : Qt.OpenHandCursor
        onPressed: (e) => {
            grabbed = Qt.point(e.x, e.y)
            const shift = e.modifiers & Qt.ShiftModifier
            selecting = e.button === Qt.LeftButton && (shift || root.overText(e.x, e.y))
            if (selecting) {
                const at = root.positionAt(e.x, e.y)
                if (!shift) root.anchor = at
                root.cursor = at
            } else if (e.button === Qt.LeftButton) {
                root.anchor = root.cursor
            }
        }
        onPositionChanged: (e) => {
            if (!pressed) {
                overText = root.overText(e.x, e.y)
            } else if (selecting) {
                root.cursor = root.positionAt(e.x, e.y)
            } else {
                root.moveBy(grabbed.x - e.x, grabbed.y - e.y)
                grabbed = Qt.point(e.x, e.y)
            }
        }
        onDoubleClicked: (e) => {  // a word
            if (!selecting) return
            const at = root.positionAt(e.x, e.y)
            const word = root.document.wordAt(at.y, at.x)
            root.anchor = Qt.point(word.x, at.y)
            root.cursor = Qt.point(word.y, at.y)
        }
        onWheel: (e) => {
            if (e.modifiers & Qt.ControlModifier) root.zoomTo(root.zoom * Math.pow(Theme.zoomStep, e.angleDelta.y / 120), e.x, e.y)
            else e.accepted = false
        }
    }
    PinchHandler {
        parent: root
        target: null
        onScaleChanged: (delta) => root.zoomTo(root.zoom * delta, centroid.position.x, centroid.position.y)
    }
    // Dragging past the edge scrolls on.
    Timer {
        running: mouse.pressed && mouse.selecting && (mouse.mouseY < 0 || mouse.mouseY > root.height)
        interval: Theme.dragScroll
        repeat: true
        onTriggered: {
            root.moveBy(0, mouse.mouseY < 0 ? mouse.mouseY : mouse.mouseY - root.height)
            root.cursor = root.positionAt(mouse.mouseX, mouse.mouseY)
        }
    }
}
