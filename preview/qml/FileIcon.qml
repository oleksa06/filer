import QtQuick

// A file as a picture: its thumbnail when there is one, the icon of its type until then.
Item {
    id: root
    property string names          // icon theme names, best first, separated by commas
    property string thumb          // address inside image://thumb/, empty for files without one
    property int size: Theme.rowIcon
    property bool dim
    width: size
    height: size
    opacity: dim ? Theme.dimmed : 1

    Image {
        readonly property int step: Theme.iconStep(Math.max(root.size, Theme.rowIcon))
        anchors.fill: parent
        source: root.names ? "image://icon/" + root.names : ""
        sourceSize: Qt.size(step, step)
        smooth: true
        mipmap: true
        fillMode: Image.PreserveAspectFit
        opacity: 1 - picture.opacity
    }
    Image {
        id: picture
        readonly property int step: root.size * Screen.devicePixelRatio > Theme.thumbSmall ? Theme.thumbLarge : Theme.thumbSmall
        anchors.fill: parent
        source: root.thumb ? "image://thumb/" + root.thumb : ""
        sourceSize: Qt.size(step, step)
        asynchronous: true
        smooth: true
        mipmap: true
        // Small pictures keep their size instead of being blown up.
        fillMode: implicitWidth > width || implicitHeight > height ? Image.PreserveAspectFit : Image.Pad
        opacity: status === Image.Ready ? 1 : 0
        Behavior on opacity { enabled: picture.status === Image.Ready; NumberAnimation { duration: Theme.quick } }
    }
}
