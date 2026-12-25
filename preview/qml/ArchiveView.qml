pragma ComponentBehavior: Bound
import QtQuick

// What is in an archive. A click on a folder opens or closes it.
Item {
    id: root
    required property PreviewLoader loader
    // As it was opened: folders that are clicked later scroll instead of growing the panel.
    property int rows: 0
    Component.onCompleted: rows = view.count
    Connections {
        target: root.loader.archive
        function onModelReset() { root.rows = root.loader.archive.rowCount() }
    }
    function scrollPage(step) {
        const max = view.originY + Math.max(0, view.contentHeight + view.bottomMargin - view.height)
        view.contentY = Math.max(view.originY, Math.min(max, view.contentY + step * view.height * Theme.pageScroll))
    }
    ListView {
        id: view
        objectName: "archiveView"
        anchors.fill: parent
        model: root.loader.archive
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        bottomMargin: Theme.gapS
        reuseItems: true
        ScrollThumb.vertical: ScrollThumb { parent: root; z: 1; anchors { right: parent.right; top: parent.top; bottom: parent.bottom } }

        delegate: Rectangle {
            id: line
            required property int index
            required property string name
            required property string iconName
            required property string sizeText
            required property int depth
            required property bool isDir
            required property bool open
            x: Theme.gapS
            width: view.width - 2 * Theme.gapS
            height: Theme.compactRow
            radius: Theme.radiusS
            color: isDir && mouse.containsMouse ? Theme.hover : Theme.clear
            Accessible.role: Accessible.ListItem
            Accessible.name: name

            Icon {
                id: arrow
                x: Theme.gapXs + Math.min(line.depth, Theme.treeDepth) * Theme.gapL
                anchors.verticalCenter: parent.verticalCenter
                visible: line.isDir
                name: "forward"
                size: Theme.fontSmall
                color: Theme.muted
                rotation: line.open ? 90 : 0
            }
            FileIcon {
                id: icon
                anchors { left: arrow.right; leftMargin: Theme.gapXs; verticalCenter: parent.verticalCenter }
                size: Theme.compactIcon
                names: line.iconName
            }
            Text {
                anchors { left: icon.right; leftMargin: Theme.gapS; right: size.left; rightMargin: Theme.gapM; verticalCenter: parent.verticalCenter }
                text: line.name
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                color: Theme.text
                font { family: Theme.font; pixelSize: Theme.fontBody }
            }
            Text {
                id: size
                anchors { right: parent.right; rightMargin: Theme.gapS; verticalCenter: parent.verticalCenter }
                text: line.sizeText
                color: Theme.muted
                font { family: Theme.font; pixelSize: Theme.fontSmall }
            }
            MouseArea { id: mouse; anchors.fill: parent; hoverEnabled: true; enabled: line.isDir; onClicked: root.loader.archive.toggle(line.index) }
        }
    }
}
