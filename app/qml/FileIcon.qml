import QtQuick

// Icon of a file from the system icon theme.
Item {
    id: root
    property string names
    property int size: Theme.rowIcon
    property bool dim
    width: size
    height: size

    Image {
        readonly property int step: Theme.iconStep(Math.max(root.size, Theme.rowIcon))
        anchors.fill: parent
        source: root.names ? "image://icon/" + root.names : ""
        sourceSize: Qt.size(step, step)
        smooth: true
        mipmap: true
        fillMode: Image.PreserveAspectFit
        opacity: root.dim ? Theme.dimmed : 1
    }
}
