import QtQuick
import Filer.Preview
import QtQuick.Templates as T

T.MenuItem {
    id: root
    property string appIcon   // icon theme names, for applications
    property string glyph     // line icon
    property string keys      // the shortcut, for people to learn
    property bool header      // a caption, not an action
    enabled: !header
    implicitWidth: Theme.menuWidth
    implicitHeight: header ? Theme.headerHeight : Theme.menuRow
    leftPadding: Theme.gapS
    rightPadding: Theme.gapS

    contentItem: Item {
        FileIcon {
            id: app
            anchors.verticalCenter: parent.verticalCenter
            visible: root.appIcon !== ""
            names: root.appIcon
            size: Theme.compactIcon
        }
        Icon {
            anchors.verticalCenter: parent.verticalCenter
            visible: root.glyph !== ""
            name: root.glyph
            size: Theme.compactIcon
            color: Theme.muted
        }
        Text {
            anchors {
                left: parent.left; right: hint.left; verticalCenter: parent.verticalCenter
                leftMargin: root.header ? 0 : Theme.compactIcon + Theme.gapS
            }
            text: root.text
            textFormat: Text.PlainText
            elide: Text.ElideRight
            color: root.header ? Theme.muted : Theme.text
            font { family: Theme.font; pixelSize: root.header ? Theme.fontSmall : Theme.fontBody }
        }
        Text {
            id: hint
            anchors { right: parent.right; verticalCenter: parent.verticalCenter }
            text: root.keys
            color: Theme.muted
            font { family: Theme.font; pixelSize: Theme.fontSmall }
        }
    }
    background: Rectangle {
        radius: Theme.radiusS
        color: root.highlighted && !root.header ? Theme.pressed : Theme.clear
    }
}
