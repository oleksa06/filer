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
        readonly property string number: files.count.toLocaleString(Qt.locale(), "f", 0)
        text: {
            if (files.state === DirModel.Failed && files.count === 0) return ""
            const chosen = root.browser.selectedCount
            if (chosen > 1) {
                const size = root.browser.selectedSize
                const text = qsTr("%1 of %2 selected").arg(chosen.toLocaleString(Qt.locale(), "f", 0)).arg(number)
                return size ? qsTr("%1, %2").arg(text).arg(size) : text
            }
            if (!root.browser.filter) return files.count === 1 ? qsTr("1 item") : qsTr("%1 items").arg(number)
            if (files.searchError) return files.searchError
            if (files.truncated) return qsTr("%1 found, there are more. Type more to narrow it down").arg(number)
            return files.searching ? qsTr("%1 found, searching…").arg(number) : qsTr("%1 found").arg(number)
        }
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
