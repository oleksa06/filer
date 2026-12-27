import QtQuick
import Filer.Preview

// Only build the scissors for files on the clipboard.
Loader {
    property int size: Theme.rowIcon
    width: size
    height: size
    sourceComponent: Rectangle {
        objectName: "cutBadge"
        radius: width / 2
        color: Theme.accent
        Icon {
            anchors.centerIn: parent
            name: "cut"
            size: parent.width
            color: Theme.accentInk
        }
    }
}
