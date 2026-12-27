import QtQuick
import Filer.Preview

// A name on one line and, for a search result, the folder it is in.
Item {
    id: root
    required property string name
    required property string where
    property bool dim
    property bool cut
    readonly property real badgeWidth: cut ? badge.width + Theme.gapXs : 0
    readonly property real textWidth: root.where ? width : label.width + badgeWidth
    implicitHeight: label.implicitHeight

    Text {
        id: label
        width: Math.min(implicitWidth, Math.max(0, (root.where ? root.width * Theme.nameShare : root.width) - root.badgeWidth))
        text: root.name
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        color: root.dim || root.cut ? Theme.muted : Theme.text
        font { family: Theme.font; pixelSize: Theme.fontBody }
    }
    CutBadge {
        id: badge
        anchors { left: label.right; leftMargin: Theme.gapXs; verticalCenter: label.verticalCenter }
        active: root.cut
    }
    Text {
        anchors { left: label.right; leftMargin: Theme.gapS + root.badgeWidth; right: parent.right; baseline: label.baseline }
        visible: root.where !== ""
        text: root.where
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        color: Theme.muted
        font { family: Theme.font; pixelSize: Theme.fontSmall }
    }
}
