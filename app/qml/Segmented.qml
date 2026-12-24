pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// A row of icons, one of which is on. The highlight slides between them.
Rectangle {
    id: root
    property var icons: []
    property var labels: []
    property int current
    signal picked(int index)

    width: icons.length * Theme.control + Theme.gapXs
    height: Theme.control
    radius: Theme.radiusM
    color: Theme.hover

    Rectangle {
        x: Theme.gapXs / 2 + root.current * Theme.control
        anchors.verticalCenter: parent.verticalCenter
        width: Theme.control
        height: Theme.control - Theme.gapXs
        radius: Theme.radiusM - Theme.gapXs / 2
        color: Theme.pressed
        Behavior on x { NumberAnimation { duration: Theme.normal; easing.type: Theme.easing } }
    }
    Row {
        x: Theme.gapXs / 2
        Repeater {
            model: root.icons
            Item {
                id: cell
                required property int index
                required property string modelData
                width: Theme.control
                height: Theme.control
                Accessible.role: Accessible.RadioButton
                Accessible.name: root.labels[index] ?? ""
                Accessible.checked: index === root.current
                Icon {
                    anchors.centerIn: parent
                    name: cell.modelData
                    color: cell.index === root.current ? Theme.text : Theme.muted
                }
                MouseArea { anchors.fill: parent; onClicked: root.picked(cell.index) }
            }
        }
    }
}
