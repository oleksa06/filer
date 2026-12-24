import QtQuick

Item {
    id: root
    property real from: 0
    property real to: 1
    property real value: 0
    signal moved(real value)

    width: Theme.sliderWidth
    height: Theme.knob
    readonly property real ratio: (value - from) / (to - from)

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: Theme.track
        radius: height / 2
        color: Theme.pressed
    }
    Rectangle {
        x: root.ratio * (root.width - width)
        width: Theme.knob
        height: Theme.knob
        radius: height / 2
        color: mouse.pressed ? Theme.text : Theme.muted
        Behavior on color { ColorAnimation { duration: Theme.quick } }
    }
    MouseArea {
        id: mouse
        anchors.fill: parent
        anchors.margins: -Theme.gapXs
        function pick(x) {
            const r = (x - Theme.gapXs - Theme.knob / 2) / (root.width - Theme.knob)
            root.moved(root.from + Math.max(0, Math.min(1, r)) * (root.to - root.from))
        }
        onPressed: (e) => pick(e.x)
        onPositionChanged: (e) => pick(e.x)
    }
}
