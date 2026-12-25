pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// Shown when there is more than one tab.
Item {
    id: root
    required property Tabs tabs
    readonly property bool wanted: tabs.count > 1
    height: wanted ? Theme.tabHeight + Theme.gapS : 0
    visible: height > 0
    clip: true
    Behavior on height { NumberAnimation { duration: Theme.quick; easing.type: Theme.easing } }

    Row {
        id: row
        anchors { left: parent.left; right: plus.left; leftMargin: Theme.gapM; rightMargin: Theme.gapXs }
        spacing: Theme.gapXs
        Repeater {
            model: root.tabs
            Rectangle {
                id: tab
                required property int index
                required property Browser browser
                readonly property bool on: index === root.tabs.currentIndex
                width: (row.width - (root.tabs.count - 1) * row.spacing) / root.tabs.count
                height: Theme.tabHeight
                radius: Theme.radiusM
                border { width: spot.over ? Theme.focusRing : 0; color: Theme.accent }
                color: spot.over ? Theme.band : on ? Theme.pressed : mouse.containsMouse ? Theme.hover : Theme.clear
                Behavior on color { ColorAnimation { duration: Theme.quick } }
                Accessible.role: Accessible.PageTab
                Accessible.name: browser.title
                Accessible.selected: on

                Text {
                    anchors {
                        left: parent.left; right: parent.right; verticalCenter: parent.verticalCenter
                        leftMargin: Theme.control; rightMargin: Theme.control
                    }
                    text: tab.browser.title
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                    horizontalAlignment: Text.AlignHCenter
                    color: tab.on ? Theme.text : Theme.muted
                    font { family: Theme.font; pixelSize: Theme.fontSmall; weight: tab.on ? Font.Medium : Font.Normal }
                }
                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.MiddleButton
                    onPressed: (e) => { if (e.button === Qt.LeftButton) root.tabs.currentIndex = tab.index }
                    onClicked: (e) => { if (e.button === Qt.MiddleButton) root.tabs.close(tab.index) }
                }
                DropSpot {
                    id: spot
                    anchors.fill: parent
                    browser: tab.browser
                    target: tab.browser.location
                }
                Timer { running: spot.present && !tab.on; interval: Theme.tabOpens; onTriggered: root.tabs.currentIndex = tab.index }
                IconButton {
                    // Sits inside the tab with the same gap on three sides and a matching corner.
                    anchors { right: parent.right; rightMargin: Theme.gapXs; verticalCenter: parent.verticalCenter }
                    width: Theme.tabHeight - 2 * Theme.gapXs
                    height: width
                    radius: Theme.radiusM - Theme.gapXs
                    glyphSize: Theme.fontSmall
                    icon: "close"
                    label: qsTr("Close Tab")
                    visible: tab.on || mouse.containsMouse || hovered
                    onClicked: root.tabs.close(tab.index)
                }
            }
        }
    }
    IconButton {
        id: plus
        anchors { right: parent.right; rightMargin: Theme.gapM }
        width: Theme.tabHeight
        height: Theme.tabHeight
        icon: "plus"
        label: qsTr("New Tab")
        onClicked: root.tabs.add()
    }
}
