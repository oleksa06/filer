import QtQuick
import Filer.Preview

Rectangle {
    id: root
    property alias icon: glyph.name
    property alias label: text.text
    property bool active
    property bool focused   // by the keyboard
    property bool faded     // a disk that is not mounted
    property bool working
    property bool canEject
    property alias target: spot.target  // the folder for files dropped here
    property alias browser: spot.browser
    signal clicked()
    signal ejectWanted()
    signal removeWanted()
    property bool atHand  // a server: is disconnected, not pulled out

    height: Theme.rowHeight
    radius: Theme.radiusM
    color: spot.over ? Theme.band : active ? Theme.pressed : mouse.containsMouse ? Theme.hover : Theme.clear
    border { width: focused || spot.over ? Theme.focusRing : 0; color: Theme.accent }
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
            right: eject.visible || spinner.visible ? eject.left : parent.right; rightMargin: Theme.gapS
            verticalCenter: parent.verticalCenter
        }
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: root.faded ? Theme.muted : Theme.text
        font { family: Theme.font; pixelSize: Theme.fontBody; weight: root.active ? Font.Medium : Font.Normal }
    }
    MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; acceptedButtons: Qt.LeftButton | Qt.RightButton; onClicked: (e) => { if (e.button === Qt.RightButton) root.removeWanted(); else root.clicked() } }
    DropSpot { id: spot; anchors.fill: parent }
    IconButton {
        id: eject
        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
        visible: root.canEject && !root.working
        icon: "eject"
        glyphSize: Theme.compactIcon
        label: (root.atHand ? qsTr("Disconnect %1") : qsTr("Eject %1")).arg(root.label)
        onClicked: root.ejectWanted()
    }
    Icon {
        id: spinner
        anchors.centerIn: eject
        visible: root.working
        name: "spinner"
        size: Theme.compactIcon
        color: Theme.muted
        RotationAnimation on rotation { running: spinner.visible; from: 0; to: 360; duration: Theme.spin; loops: Animation.Infinite }
    }
}
