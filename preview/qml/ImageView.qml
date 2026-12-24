import QtQuick

// A picture that can be brought closer: wheel or pinch at the pointer, drag to
// move around, double click between the whole picture and its real size.
Item {
    id: root
    required property PreviewLoader loader
    property size room: Qt.size(width, height)  // the largest this view may become

    readonly property size natural: loader.imageSize
    readonly property real fit: Math.min(1, room.width / Math.max(1, natural.width), room.height / Math.max(1, natural.height))
    readonly property real most: Math.max(Theme.zoomLeast, Theme.zoomPixel / (fit * Screen.devicePixelRatio))
    property real zoom: 1                       // 1: the whole picture
    property point shift                        // of its middle from ours
    readonly property size shown: Qt.size(natural.width * fit * zoom, natural.height * fit * zoom)

    // `x`, `y`: the point that stays in place, from the middle of the view.
    function zoomTo(value, x, y) {
        const next = Math.max(1, Math.min(most, value))
        const k = next / zoom
        zoom = next
        moveTo(x - (x - shift.x) * k, y - (y - shift.y) * k)
        if (shown.width * Screen.devicePixelRatio > loader.decodedWidth + 1) loader.refine()
    }
    function moveTo(x, y) {
        const w = Math.max(0, (shown.width - Math.min(room.width, shown.width)) / 2)
        const h = Math.max(0, (shown.height - Math.min(room.height, shown.height)) / 2)
        shift = Qt.point(Math.max(-w, Math.min(w, x)), Math.max(-h, Math.min(h, y)))
    }
    function zoomBy(steps) { zoomTo(zoom * Math.pow(Theme.zoomStep, steps), 0, 0) }
    function zoomFit() { zoomTo(1, 0, 0) }

    clip: true
    Connections {
        target: root.loader
        function onSerialChanged() { root.zoom = 1; root.shift = Qt.point(0, 0) }
    }
    ImageItem {
        x: (root.width - width) / 2 + root.shift.x
        y: (root.height - height) / 2 + root.shift.y
        width: root.shown.width
        height: root.shown.height
        image: root.loader.image
    }
    MouseArea {
        id: mouse
        property point grabbed
        anchors.fill: parent
        cursorShape: root.zoom <= 1 ? Qt.ArrowCursor : pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        onPressed: (e) => grabbed = Qt.point(e.x - root.shift.x, e.y - root.shift.y)
        onPositionChanged: (e) => root.moveTo(e.x - grabbed.x, e.y - grabbed.y)
        onDoubleClicked: (e) => {
            const real = 1 / (root.fit * Screen.devicePixelRatio)
            root.zoomTo(root.zoom > 1 ? 1 : real > 1.01 ? real : Theme.zoomLeast / 2, e.x - width / 2, e.y - height / 2)
        }
        onWheel: (e) => root.zoomTo(root.zoom * Math.pow(Theme.zoomStep, e.angleDelta.y / 120),
                                    e.x - width / 2, e.y - height / 2)
    }
    PinchHandler {
        target: null
        onScaleChanged: (delta) => root.zoomTo(root.zoom * delta, centroid.position.x - root.width / 2,
                                               centroid.position.y - root.height / 2)
    }
}
