import QtQuick
import Filer.Preview
import QtQuick.Templates as T

T.Menu {
    id: root
    implicitWidth: Theme.menuWidth + leftPadding + rightPadding
    implicitHeight: Math.min(contentHeight + topPadding + bottomPadding, Theme.menuMaxHeight)
    padding: Theme.gapXs
    margins: Theme.gapS
    modal: false

    contentItem: ListView {
        implicitHeight: contentHeight
        model: root.contentModel
        currentIndex: root.currentIndex
        clip: true
        interactive: contentHeight > height
        boundsBehavior: Flickable.StopAtBounds
    }
    background: Rectangle {
        radius: Theme.radiusM
        color: Theme.raised
        border { width: Theme.hairline; color: Theme.line }
    }
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.quick } }
    exit: Transition { NumberAnimation { property: "opacity"; to: 0; duration: Theme.quick } }
}
