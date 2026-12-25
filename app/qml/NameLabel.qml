import QtQuick
import Filer.Preview

// A name on one line and, for a search result, the folder it is in.
Item {
    id: root
    required property string name
    required property string where
    property bool dim
    readonly property real textWidth: root.where ? width : label.width
    implicitHeight: label.implicitHeight

    Text {
        id: label
        width: Math.min(implicitWidth, root.where ? root.width * Theme.nameShare : root.width)
        text: root.name
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        color: root.dim ? Theme.muted : Theme.text
        font { family: Theme.font; pixelSize: Theme.fontBody }
    }
    Text {
        anchors { left: label.right; leftMargin: Theme.gapS; right: parent.right; baseline: label.baseline }
        visible: root.where !== ""
        text: root.where
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        color: Theme.muted
        font { family: Theme.font; pixelSize: Theme.fontSmall }
    }
}
