pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

Item {
    id: root
    required property Browser browser
    required property RubberBand band
    property int dropRow: -1  // the folder that gets what is being dragged
    readonly property int rowStep: 1
    readonly property int colStep: 0
    readonly property int pageStep: Math.max(1, Math.floor(view.height / Theme.rowHeight) - 1)
    readonly property int dateWidth: width < Theme.hideDateBelow ? 0 : Theme.columnDate
    readonly property int kindWidth: width < Theme.hideKindBelow ? 0 : Theme.columnKind
    readonly property int inset: Theme.gapM
    readonly property Item flick: view
    readonly property bool centered: false  // names below icons
    // Where files are, for the rubber band: lines, and places in a line.
    readonly property bool sideways: false
    readonly property int perLine: 1
    readonly property var lineCell: ({ size: Theme.rowHeight, before: 0, after: 0 })
    readonly property var placeCell: ({ size: Math.max(1, width), before: 0, after: 0 })
    signal menuWanted(int row)
    signal tabWanted(int row)
    signal focusWanted()

    component Cell: Text {
        height: parent.height
        verticalAlignment: Text.AlignVCenter
        textFormat: Text.PlainText
        elide: Text.ElideRight
        visible: width > 0
        color: Theme.muted
        font { family: Theme.font; pixelSize: Theme.fontBody }
    }
    component Heading: Item {
        id: heading
        property string label
        property int key
        property bool alignRight
        readonly property bool on: root.browser.sortKey === key
        height: Theme.headerHeight
        visible: width > 0
        Row {
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: heading.alignRight ? parent.right : undefined
            spacing: Theme.gapXs
            Text {
                text: heading.label
                color: heading.on ? Theme.text : Theme.muted
                font { family: Theme.font; pixelSize: Theme.fontSmall; weight: heading.on ? Font.Medium : Font.Normal }
            }
            Icon {
                anchors.verticalCenter: parent.verticalCenter
                visible: heading.on
                size: Theme.fontSmall
                name: root.browser.sortDescending ? "down" : "up"
                color: Theme.muted
            }
        }
        MouseArea { anchors.fill: parent; onClicked: root.browser.sortBy(heading.key) }
    }

    Row {
        id: header
        x: root.inset + Theme.gapS
        width: root.width - 2 * x
        Heading {
            label: qsTr("Name"); key: Browser.ByName
            width: header.width - dateHead.width - sizeHead.width - kindHead.width
        }
        Heading { id: dateHead; label: qsTr("Date Modified"); key: Browser.ByDate; width: root.dateWidth }
        Heading { id: sizeHead; label: qsTr("Size"); key: Browser.BySize; width: Theme.columnSize; alignRight: true }
        Item {
            id: kindHead
            width: root.kindWidth
            height: Theme.headerHeight
            Heading { x: Theme.gapL; width: Math.max(0, parent.width - x); label: qsTr("Kind"); key: Browser.ByKind }
        }
    }

    ListView {
        id: view
        anchors { fill: parent; topMargin: Theme.headerHeight }
        model: root.browser.model
        clip: true
        reuseItems: true
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.NoButton  // the mouse selects and drags files
        bottomMargin: Theme.gapM
        cacheBuffer: Math.max(0, height)
        ScrollThumb.vertical: ScrollThumb {}

        // Folder sizes are counted only for the rows on screen.
        readonly property int firstShown: Math.max(0, Math.floor(contentY / Theme.rowHeight))
        readonly property int lastShown: Math.floor((contentY + height) / Theme.rowHeight)
        onFirstShownChanged: root.browser.model.setSizeWindow(firstShown, lastShown)
        onLastShownChanged: root.browser.model.setSizeWindow(firstShown, lastShown)
        Component.onCompleted: root.browser.model.setSizeWindow(firstShown, lastShown)
        Component.onDestruction: root.browser.model.setSizeWindow(-1, -1)

        delegate: Item {
            id: line
            required property int index
            required property string name
            required property string iconName
            required property string thumb
            required property string where
            readonly property Item iconItem: icon
            readonly property Item nameItem: label
            readonly property FileMouse hand: mouse
            readonly property bool dropping: index === root.dropRow
            required property bool isDir
            required property string date
            required property string sizeText
            required property string kind
            required property bool dim
            readonly property bool current: index === root.browser.currentRow
            readonly property bool cut: Operations.isCut(root.browser, index, Operations.cutSerial)
            readonly property bool selected: root.browser.isSelected(index, root.browser.selectionSerial)
            readonly property color ink: selected ? Theme.text : Theme.muted
            width: view.width
            height: Theme.rowHeight
            Accessible.role: Accessible.ListItem
            Accessible.name: name
            Accessible.selected: selected
            Accessible.description: cut ? qsTr("Cut") : ""

            Rectangle {
                anchors { fill: parent; leftMargin: root.inset; rightMargin: root.inset }
                radius: Theme.radiusM
                color: line.dropping ? Theme.band : line.selected ? Theme.selected : mouse.containsMouse && !root.band.active && !Operations.dragging ? Theme.hover : Theme.clear
                border { width: line.dropping || line.current && root.browser.cursorShown ? Theme.focusRing : 0; color: Theme.accent }
            }
            Row {
                x: header.x
                width: header.width
                height: parent.height
                Item {
                    width: parent.width - root.dateWidth - Theme.columnSize - root.kindWidth
                    height: parent.height
                    FileIcon {
                        id: icon
                        anchors.verticalCenter: parent.verticalCenter
                        names: line.iconName
                        thumb: line.thumb
                        dim: line.dim || line.cut
                    }
                    NameLabel {
                        id: label
                        anchors {
                            left: icon.right; leftMargin: Theme.gapS
                            right: parent.right; rightMargin: Theme.gapM
                            verticalCenter: parent.verticalCenter
                        }
                        name: line.name
                        where: line.where
                        dim: line.dim
                        cut: line.cut
                    }
                }
                Cell { width: root.dateWidth; text: line.date; color: line.ink }
                Cell { width: Theme.columnSize; text: line.sizeText; color: line.ink; horizontalAlignment: Text.AlignRight }
                Cell { width: root.kindWidth; leftPadding: Theme.gapL; text: line.kind; color: line.ink }
            }
            FileMouse {
                id: mouse
                anchors.fill: parent
                browser: root.browser
                band: root.band
                row: line.index
                grip: header.x + icon.width + Theme.gapS + label.textWidth
                hoverEnabled: true
                onMenuWanted: root.menuWanted(row)
                onTabWanted: root.tabWanted(row)
                onFocusWanted: root.focusWanted()
            }
        }
    }
}
