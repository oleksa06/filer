pragma ComponentBehavior: Bound
import QtQuick

GridView {
    id: view
    required property Browser browser
    property int iconSize: Theme.iconDefault
    readonly property int columns: Math.max(1, Math.floor(width / (Math.max(iconSize + 2 * Theme.tilePad + Theme.tileSide,
                                                                          Theme.tileMinWidth))))
    readonly property int rowStep: columns       // rows of the model per arrow key
    readonly property int colStep: 1
    readonly property int pageStep: columns * Math.max(1, Math.floor(height / cellHeight) - 1)

    anchors.leftMargin: Theme.gapM
    anchors.rightMargin: Theme.gapM
    model: browser.model
    clip: true
    reuseItems: true
    boundsBehavior: Flickable.StopAtBounds
    topMargin: Theme.gapXs
    bottomMargin: Theme.gapM
    cellWidth: Math.floor(width / columns)
    cellHeight: iconSize + 2 * Theme.tilePad + Theme.gapXs + Theme.tileText + Theme.gapM
    cacheBuffer: Math.max(0, height)

    ScrollThumb.vertical: ScrollThumb { parent: view.parent; anchors { top: view.top; bottom: view.bottom; right: parent.right } }

    delegate: Item {
        id: tile
        required property int index
        required property string name
        required property string iconName
        required property bool dim
        readonly property bool current: index === view.browser.currentRow
        width: view.cellWidth
        height: view.cellHeight
        Accessible.role: Accessible.ListItem
        Accessible.name: name
        Accessible.selected: current

        Rectangle {
            id: backing
            anchors.horizontalCenter: parent.horizontalCenter
            width: view.iconSize + 2 * Theme.tilePad
            height: width
            radius: Theme.radiusL
            color: tile.current ? Theme.pressed : mouse.containsMouse ? Theme.hover : Theme.clear
            FileIcon {
                anchors.centerIn: parent
                size: view.iconSize
                names: tile.iconName
                dim: tile.dim
            }
        }
        Rectangle {
            anchors.centerIn: label
            width: Math.min(label.contentWidth, label.width) + 2 * Theme.gapXs + Theme.gapXs
            height: label.contentHeight + Theme.gapXs
            radius: Theme.radiusS
            color: Theme.accent
            visible: tile.current
        }
        Text {
            id: label
            anchors { top: backing.bottom; topMargin: Theme.gapXs; horizontalCenter: parent.horizontalCenter }
            width: parent.width - 2 * Theme.gapS
            text: tile.name
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            lineHeight: Theme.lineTight
            color: tile.current ? Theme.accentInk : tile.dim ? Theme.muted : Theme.text
            font { family: Theme.font; pixelSize: Theme.fontBody }
        }
        FileMouse {
            id: mouse
            anchors { fill: parent; leftMargin: Theme.gapXs; rightMargin: Theme.gapXs; bottomMargin: Theme.gapS }
            browser: view.browser
            row: tile.index
            hoverEnabled: true
        }
    }
}
