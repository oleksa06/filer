pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// Small icons in columns that run top to bottom, as many names as fit.
GridView {
    id: view
    required property Browser browser
    required property RubberBand band
    property int dropRow: -1  // the folder that gets what is being dragged
    readonly property Item flick: view
    readonly property bool centered: false  // names below icons
    // Where files are, for the rubber band: lines, and places in a line.
    readonly property bool sideways: true
    readonly property int perLine: perColumn
    readonly property var lineCell: ({ size: cellWidth, before: 0, after: Theme.gapS })
    readonly property var placeCell: ({ size: cellHeight, before: 0, after: 0 })
    signal menuWanted(int row)
    signal tabWanted(int row)
    signal focusWanted()
    readonly property int perColumn: Math.max(1, Math.floor((height - bottomMargin) / cellHeight))
    readonly property int columns: Math.max(1, Math.floor(width / Theme.compactColumn))
    readonly property int rowStep: 1
    readonly property int colStep: perColumn
    readonly property int pageStep: perColumn * columns

    anchors { fill: parent; leftMargin: Theme.gapM; rightMargin: Theme.gapM }
    model: browser.model
    flow: GridView.FlowTopToBottom
    clip: true
    reuseItems: true
    boundsBehavior: Flickable.StopAtBounds
    acceptedButtons: Qt.NoButton  // the mouse selects and drags files
    bottomMargin: Theme.gapM
    cellWidth: Math.floor(width / columns)
    cellHeight: Theme.compactRow
    cacheBuffer: Math.max(0, width)

    ScrollThumb.horizontal: ScrollThumb {}

    // A vertical wheel moves the columns sideways.
    WheelHandler {
        acceptedDevices: PointerDevice.Mouse
        onWheel: (e) => {
            const delta = e.angleDelta.y || e.angleDelta.x
            const max = Math.max(0, view.contentWidth - view.width)
            view.contentX = Math.max(0, Math.min(max, view.contentX - delta / 120 * view.cellWidth))
        }
    }

    delegate: Item {
        id: cell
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
        height: Theme.compactRow
        Accessible.role: Accessible.ListItem
        Accessible.name: name
        Accessible.selected: selected
        Accessible.description: cut ? qsTr("Cut") : ""

        Rectangle {
            anchors { fill: parent; rightMargin: Theme.gapS }
            radius: Theme.radiusS
            color: cell.dropping ? Theme.band : cell.selected ? Theme.selected : mouse.containsMouse && !view.band.active && !Operations.dragging ? Theme.hover : Theme.clear
            border { width: cell.dropping || cell.current && view.browser.cursorShown ? Theme.focusRing : 0; color: Theme.accent }
        }
        FileIcon {
            id: icon
            x: Theme.gapS
            anchors.verticalCenter: parent.verticalCenter
            size: Theme.compactIcon
            names: cell.iconName
            thumb: cell.thumb
            dim: cell.dim || cell.cut
        }
        NameLabel {
            id: label
            anchors {
                left: icon.right; leftMargin: Theme.gapS
                right: parent.right; rightMargin: Theme.gapL
                verticalCenter: parent.verticalCenter
            }
            name: cell.name
            where: cell.where
            dim: cell.dim
            cut: cell.cut
        }
        FileMouse {
            id: mouse
            anchors.fill: parent
            browser: view.browser
            band: view.band
            row: cell.index
            grip: label.x + label.textWidth
            hoverEnabled: true
            onMenuWanted: view.menuWanted(row)
            onTabWanted: view.tabWanted(row)
            onFocusWanted: view.focusWanted()
        }
    }
}
