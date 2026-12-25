pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// The path as links. When it does not fit, the end stays and the start fades out.
Item {
    id: root
    required property Browser browser
    clip: true
    height: Theme.control
    signal editWanted()
    readonly property bool overflow: row.width > width

    // The current folder and the free space beside it start typing.
    TapHandler { onTapped: root.editWanted() }

    Row {
        id: row
        x: Math.min(0, root.width - width)
        Repeater {
            model: root.browser.crumbs
            Row {
                id: crumb
                required property int index
                required property string modelData
                readonly property bool last: index === root.browser.crumbs.length - 1
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    // Shapes may paint past the clip, so hide what slides out.
                    visible: crumb.index > 0 && crumb.x + row.x >= 0
                    name: "forward"
                    size: Theme.fontSmall
                    color: Theme.muted
                }
                Rectangle {
                    width: label.width + 2 * Theme.gapS
                    height: Theme.control
                    radius: Theme.radiusM
                    border { width: spot.over ? Theme.focusRing : 0; color: Theme.accent }
                    color: spot.over ? Theme.band : mouse.containsMouse && !crumb.last ? Theme.hover : Theme.clear
                    Text {
                        id: label
                        anchors.centerIn: parent
                        width: Math.min(implicitWidth, Theme.compactColumn)
                        text: crumb.modelData
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        color: crumb.last ? Theme.text : Theme.muted
                        font {
                            family: Theme.font
                            pixelSize: Theme.fontTitle
                            weight: crumb.last ? Font.DemiBold : Font.Normal
                        }
                    }
                    DropSpot { id: spot; anchors.fill: parent; browser: root.browser; target: root.browser.location ? root.browser.crumbPath(crumb.index) : "" }
                    MouseArea {
                        id: mouse
                        anchors.fill: parent
                        enabled: !crumb.last
                        hoverEnabled: true
                        onClicked: root.browser.openCrumb(crumb.index)
                    }
                }
            }
        }
    }
    Rectangle {
        visible: root.overflow
        width: Theme.control
        height: parent.height
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Theme.bg }
            GradientStop { position: 1; color: Qt.alpha(Theme.bg, 0) }
        }
    }
}
