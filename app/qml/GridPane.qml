pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

GridView {
    id: view
    required property Browser browser
    readonly property Item flick: view
    signal menuWanted(int row)
    signal tabWanted(int row)
    signal focusWanted()
    property int iconSize: Theme.iconDefault
    readonly property int columns: Math.max(1, Math.floor(width / (Math.max(iconSize + 2 * Theme.tilePad + Theme.tileSide,
                                                                          Theme.tileMinWidth))))
    readonly property int rowStep: columns       // rows of the model per arrow key
    readonly property int colStep: 1
    readonly property int pageStep: columns * Math.max(1, Math.floor(height / cellHeight) - 1)

    anchors { fill: parent; leftMargin: Theme.gapM; rightMargin: Theme.gapM }
    model: browser.model
    clip: true
    reuseItems: true
    boundsBehavior: Flickable.StopAtBounds
    topMargin: Theme.gapXs
    bottomMargin: Theme.gapM
    cellWidth: Math.floor(width / columns)
    cellHeight: iconSize + 2 * Theme.tilePad + Theme.gapXs + Theme.tileText + Theme.gapS
    cacheBuffer: Math.max(0, height)

    ScrollThumb.vertical: ScrollThumb { parent: view.parent; anchors { top: view.top; bottom: view.bottom; right: parent.right } }

    delegate: Item {
        id: tile
        required property int index
        required property string name
        required property string iconName
        required property string thumb
        required property string where
        readonly property Item iconItem: icon
        required property bool dim
        readonly property bool current: index === view.browser.currentRow
        width: view.cellWidth
        height: view.cellHeight
        Accessible.role: Accessible.ListItem
        Accessible.name: name
        Accessible.selected: current

        // One shape holds the icon and the name.
        Rectangle {
            id: plate
            anchors { top: parent.top; horizontalCenter: parent.horizontalCenter }
            width: parent.width - Theme.gapS
            height: label.y + label.height + (place.visible ? place.height : 0) + Theme.tilePad
            radius: Theme.radiusL
            color: tile.current ? Theme.selected : mouse.containsMouse ? Theme.hover : Theme.clear
        }
        FileIcon {
            id: icon
            anchors { top: parent.top; topMargin: Theme.tilePad; horizontalCenter: parent.horizontalCenter }
            size: view.iconSize
            names: tile.iconName
            thumb: tile.thumb
            dim: tile.dim
        }
        Text {
            id: label
            anchors { top: icon.bottom; topMargin: Theme.gapXs; horizontalCenter: parent.horizontalCenter }
            width: parent.width - 2 * Theme.gapS
            text: tile.name
            textFormat: Text.PlainText
            wrapMode: tile.where ? Text.NoWrap : Text.Wrap
            maximumLineCount: tile.where ? 1 : 2
            elide: tile.where ? Text.ElideMiddle : Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            lineHeight: Theme.lineTight
            color: tile.dim ? Theme.muted : Theme.text
            font { family: Theme.font; pixelSize: Theme.fontBody }
        }
        Text {
            id: place
            anchors { top: label.bottom; horizontalCenter: parent.horizontalCenter }
            visible: tile.where !== ""
            width: label.width
            text: tile.where
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            horizontalAlignment: Text.AlignHCenter
            color: Theme.muted
            font { family: Theme.font; pixelSize: Theme.fontSmall }
        }
        FileMouse {
            id: mouse
            anchors.fill: plate  // around it is free space
            browser: view.browser
            row: tile.index
            hoverEnabled: true
            onMenuWanted: view.menuWanted(row)
            onTabWanted: view.tabWanted(row)
            onFocusWanted: view.focusWanted()
        }
    }
}
