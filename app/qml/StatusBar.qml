import QtQuick
import Filer.Preview

Item {
    id: root
    required property Browser browser
    property bool sizable
    property int iconSize
    signal iconSizePicked(int size)
    height: Theme.statusHeight

    Text {
        x: Theme.gapL
        anchors.verticalCenter: parent.verticalCenter
        readonly property DirModel files: root.browser.model
        text: files.state === DirModel.Failed && files.count === 0 ? "" : files.count === 1 ? qsTr("1 item") : qsTr("%1 items").arg(files.count.toLocaleString(Qt.locale(), "f", 0))
        color: Theme.muted
        font { family: Theme.font; pixelSize: Theme.fontSmall }
    }
    Slider {
        anchors { right: parent.right; rightMargin: Theme.gapL; verticalCenter: parent.verticalCenter }
        visible: root.sizable
        from: Theme.iconMin
        to: Theme.iconMax
        value: root.iconSize
        onMoved: (v) => root.iconSizePicked(Math.round(v))
    }
}
