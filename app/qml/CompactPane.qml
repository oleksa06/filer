pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// Small icons in columns that run top to bottom, as many names as fit.
GridView {
    id: view
    required property Browser browser
    readonly property Item flick: view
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
        readonly property Item iconItem: icon
        required property bool dim
        readonly property bool current: index === view.browser.currentRow
        width: view.cellWidth
        height: Theme.compactRow
        Accessible.role: Accessible.ListItem
        Accessible.name: name
        Accessible.selected: current

        Rectangle {
            anchors { fill: parent; rightMargin: Theme.gapS }
            radius: Theme.radiusS
            color: cell.current ? Theme.selected : mouse.containsMouse ? Theme.hover : Theme.clear
        }
        FileIcon {
            id: icon
            x: Theme.gapS
            anchors.verticalCenter: parent.verticalCenter
            size: Theme.compactIcon
            names: cell.iconName
            thumb: cell.thumb
            dim: cell.dim
        }
        Text {
            anchors {
                left: icon.right; leftMargin: Theme.gapS
                right: parent.right; rightMargin: Theme.gapL
                verticalCenter: parent.verticalCenter
            }
            text: cell.name
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            color: cell.dim ? Theme.muted : Theme.text
            font { family: Theme.font; pixelSize: Theme.fontBody }
        }
        FileMouse {
            id: mouse
            anchors.fill: parent
            browser: view.browser
            row: cell.index
            hoverEnabled: true
            onMenuWanted: view.menuWanted(row)
            onTabWanted: view.tabWanted(row)
            onFocusWanted: view.focusWanted()
        }
    }
}
