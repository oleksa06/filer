pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// One of a few: { id, name, ready }.
Grid {
    id: root
    property var options: []
    property int chosen: 0
    signal accepted()  // Enter on one of them

    width: parent ? parent.width : 0
    spacing: Theme.gapXs
    columns: options.length
    Repeater {
        model: root.options
        Rectangle {
            id: chip
            required property var modelData
            required property int index
            readonly property bool on: index === root.chosen
            objectName: "kind" + modelData.id
            activeFocusOnTab: true
            width: (root.width - (root.columns - 1) * root.spacing) / root.columns
            height: Theme.control
            radius: Theme.radiusM
            color: on ? Theme.selected : mouse.pressed ? Theme.pressed : mouse.containsMouse ? Theme.hover : Theme.clear
            border { width: activeFocus ? Theme.focusRing : Theme.hairline; color: activeFocus ? Theme.accent : Theme.line }
            Accessible.role: Accessible.RadioButton
            Accessible.name: modelData.name
            Accessible.checked: on
            Accessible.onPressAction: root.chosen = index
            Keys.onSpacePressed: root.chosen = index
            Keys.onReturnPressed: { root.chosen = index; root.accepted() }
            Keys.onEnterPressed: { root.chosen = index; root.accepted() }
            Text {
                anchors.centerIn: parent
                text: chip.modelData.name
                textFormat: Text.PlainText
                opacity: chip.modelData.ready ? 1 : Theme.disabled
                color: Theme.text
                font { family: Theme.font; pixelSize: Theme.fontBody; weight: chip.on ? Font.DemiBold : Font.Normal }
            }
            MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: root.chosen = chip.index }
        }
    }
}
