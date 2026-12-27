pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

GridView {
    id: view
    required property Browser browser
    required property RubberBand band
    property int dropRow: -1  // the folder that gets what is being dragged
    readonly property Item flick: view
    readonly property bool centered: true  // names below icons
    // Where files are, for the rubber band: lines, and places in a line.
    readonly property bool sideways: false
    readonly property int perLine: columns
    readonly property var lineCell: ({ size: cellHeight, before: 0, after: Theme.gapS })
    readonly property var placeCell: ({ size: cellWidth, before: Theme.gapS / 2, after: Theme.gapS / 2 })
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
    acceptedButtons: Qt.NoButton  // the mouse selects and drags files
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
        readonly property Item nameItem: label
        readonly property FileMouse hand: mouse
        readonly property bool dropping: index === view.dropRow
        required property bool isDir
        required property bool dim
        readonly property bool current: index === view.browser.currentRow
        readonly property bool cut: Operations.isCut(view.browser, index, Operations.cutSerial)
        readonly property bool selected: view.browser.isSelected(index, view.browser.selectionSerial)
        width: view.cellWidth
        height: view.cellHeight
        Accessible.role: Accessible.ListItem
        Accessible.name: name
        Accessible.selected: selected
        Accessible.description: cut ? qsTr("Cut") : ""

        // One shape holds the icon and the name.
        Rectangle {
            id: plate
            anchors { top: parent.top; horizontalCenter: parent.horizontalCenter }
            width: parent.width - Theme.gapS
            height: label.y + label.height + (place.visible ? place.height : 0) + Theme.tilePad
            radius: Theme.radiusL
            color: tile.dropping ? Theme.band : tile.selected ? Theme.selected : mouse.containsMouse && !view.band.active && !Operations.dragging ? Theme.hover : Theme.clear
            border { width: tile.dropping || tile.current && view.browser.cursorShown ? Theme.focusRing : 0; color: Theme.accent }
        }
        FileIcon {
            id: icon
            anchors { top: parent.top; topMargin: Theme.tilePad; horizontalCenter: parent.horizontalCenter }
            size: view.iconSize
            names: tile.iconName
            thumb: tile.thumb
            dim: tile.dim || tile.cut
        }
        CutBadge {
            anchors { bottom: icon.bottom; right: icon.right; rightMargin: -Theme.gapXs }
            active: tile.cut
            size: Theme.rowIcon + Theme.gapXs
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
            color: tile.dim || tile.cut ? Theme.muted : Theme.text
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
            band: view.band
            row: tile.index
            hoverEnabled: true
            onMenuWanted: view.menuWanted(row)
            onTabWanted: view.tabWanted(row)
            onFocusWanted: view.focusWanted()
        }
    }
}
