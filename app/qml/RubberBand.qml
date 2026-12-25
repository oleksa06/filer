import QtQuick
import Filer.Preview

// The frame drawn with the mouse from free space; what it touches is selected.
// It sits beside the rows, not in them: rows come and go while it scrolls.
Item {
    id: root
    required property Browser browser
    required property var pane  // GridPane, ListPane or CompactPane
    readonly property var flick: pane ? pane.flick : null
    property bool onFile        // the press hit a file, which is dragged itself
    property int row            // that file
    readonly property alias held: hand.active
    signal dragWanted(row: int)
    // The end of a drag of files never reaches us: let go of the mouse before it starts.
    function letGo() {
        hand.enabled = false
        hand.enabled = true
    }
    readonly property alias active: hand.drawing
    property int modifiers      // keys held at the press
    property point start        // in the content, so it scrolls away with the rows
    property point at           // in the visible part

    function update() {
        const x = flick.contentX + Math.max(0, Math.min(flick.width, at.x)) - flick.originX
        const y = flick.contentY + Math.max(0, Math.min(flick.height, at.y)) - flick.originY
        const left = Math.min(start.x, x), top = Math.min(start.y, y)
        const right = Math.max(start.x, x), bottom = Math.max(start.y, y)
        frame.x = left + flick.originX
        frame.y = top + flick.originY
        frame.width = right - left
        frame.height = bottom - top
        const lines = pane.sideways ? touched(left, right, pane.lineCell) : touched(top, bottom, pane.lineCell)
        const places = pane.sideways ? touched(top, bottom, pane.placeCell) : touched(left, right, pane.placeCell)
        browser.selectBlock(lines[0], lines[1], places[0], places[1], pane.perLine)
    }
    // First and last cell between two points; a cell has free space at its ends.
    function touched(from, to, cell) {
        return [Math.floor((from + cell.after) / cell.size), Math.ceil((to - cell.before) / cell.size) - 1]
    }

    DragHandler {
        id: hand
        property bool drawing: false
        target: null
        acceptedButtons: Qt.LeftButton
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onActiveChanged: {
            if (!active) {
                drawing = false
                return
            }
            if (root.onFile) return root.dragWanted(root.row)
            const from = root.mapToItem(root.flick, centroid.pressPosition.x, centroid.pressPosition.y)
            if (!root.flick || from.y < 0) return
            root.start = Qt.point(root.flick.contentX + from.x - root.flick.originX, root.flick.contentY + from.y - root.flick.originY)
            root.at = root.mapToItem(root.flick, centroid.position.x, centroid.position.y)
            root.browser.beginBlock(!!(root.modifiers & Qt.ShiftModifier), !!(root.modifiers & Qt.ControlModifier))
            drawing = true
            root.update()
        }
        onCentroidChanged: {
            if (!drawing) return
            root.at = root.mapToItem(root.flick, centroid.position.x, centroid.position.y)
            root.update()
        }
    }
    // Beyond the edge the rows move on, the faster the further.
    FrameAnimation {
        running: hand.drawing
        onTriggered: {
            const f = root.flick, sideways = root.pane.sideways
            const pos = sideways ? root.at.x : root.at.y, size = sideways ? f.width : f.height
            const beyond = pos < 0 ? pos : Math.max(0, pos - size)
            if (!beyond) return
            const step = beyond * Theme.bandScroll * frameTime
            if (sideways) f.contentX = Math.max(f.originX, Math.min(f.originX + Math.max(0, f.contentWidth - f.width), f.contentX + step))
            else f.contentY = Math.max(f.originY - f.topMargin, Math.min(Math.max(f.originY - f.topMargin, f.originY + f.contentHeight + f.bottomMargin - f.height), f.contentY + step))
            root.update()
        }
    }
    Rectangle {
        id: frame
        parent: root.flick ? root.flick.contentItem : root
        z: 1
        visible: hand.drawing
        radius: Theme.gapXs
        color: Theme.band
        border { width: Theme.hairline; color: Theme.bandEdge }
    }
}
