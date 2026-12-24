import QtQuick
import Filer.Preview

Rectangle {
    id: root
    property alias icon: glyph.name
    property alias label: text.text
    property bool active
    signal clicked()

    height: Theme.rowHeight
    radius: Theme.radiusM
    color: active ? Theme.pressed : mouse.containsMouse ? Theme.hover : Theme.clear
    Behavior on color { ColorAnimation { duration: Theme.quick } }
    Accessible.role: Accessible.ListItem
    Accessible.name: label
    Accessible.selected: active

    Icon {
        id: glyph
        x: Theme.gapS
        anchors.verticalCenter: parent.verticalCenter
        color: root.active ? Theme.text : Theme.muted
    }
    Text {
        id: text
        anchors {
            left: glyph.right; leftMargin: Theme.gapS
            right: parent.right; rightMargin: Theme.gapS
            verticalCenter: parent.verticalCenter
        }
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Theme.text
        font { family: Theme.font; pixelSize: Theme.fontBody; weight: root.active ? Font.Medium : Font.Normal }
    }
    MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: root.clicked() }
}
