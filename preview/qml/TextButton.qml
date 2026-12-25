import QtQuick

Rectangle {
    id: root
    property alias text: label.text
    property bool strong  // the main one
    signal clicked()

    width: label.implicitWidth + 2 * Theme.gapM
    height: Theme.control
    radius: Theme.radiusM
    opacity: enabled ? 1 : Theme.disabled
    color: strong ? Theme.accent : mouse.pressed ? Theme.pressed : mouse.containsMouse ? Theme.hover : Theme.clear
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: clicked()

    Text {
        id: label
        anchors.centerIn: parent
        textFormat: Text.PlainText
        color: root.strong ? Theme.accentInk : Theme.text
        font { family: Theme.font; pixelSize: Theme.fontBody; weight: Font.Medium }
    }
    MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; onClicked: root.clicked() }
}
