pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

// Work that takes a while: how far it is, and a way to stop it.
Column {
    id: root
    spacing: Theme.gapS
    Repeater {
        model: Operations
        Rectangle {
            id: card
            required property int job
            required property string title
            required property string detail
            required property real part
            required property bool stopping
            width: root.width
            height: facts.height + 2 * Theme.gapS
            radius: Theme.radiusM
            color: Theme.raised
            border { width: Theme.hairline; color: Theme.line }
            Accessible.role: Accessible.ProgressBar
            Accessible.name: title

            Column {
                id: facts
                x: Theme.gapM
                y: Theme.gapS
                width: parent.width - 2 * Theme.gapM
                spacing: Theme.gapXs
                Item {
                    width: parent.width
                    height: stop.height
                    Text {
                        anchors { left: parent.left; right: stop.left; verticalCenter: parent.verticalCenter }
                        text: card.title
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        color: Theme.text
                        font { family: Theme.font; pixelSize: Theme.fontSmall; weight: Font.Medium }
                    }
                    IconButton {
                        id: stop
                        anchors { right: parent.right; rightMargin: -Theme.gapXs }
                        width: Theme.rowIcon
                        height: Theme.rowIcon
                        radius: Theme.radiusS
                        glyphSize: Theme.fontSmall
                        icon: "close"
                        label: qsTr("Stop")
                        enabled: !card.stopping
                        onClicked: Operations.stop(card.job)
                    }
                }
                Rectangle {
                    width: parent.width
                    height: Theme.track
                    radius: height / 2
                    color: Theme.pressed
                    Rectangle {
                        width: parent.width * card.part
                        height: parent.height
                        radius: height / 2
                        color: Theme.accent
                    }
                }
                Text {
                    width: parent.width
                    text: card.detail
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    color: Theme.muted
                    font { family: Theme.font; pixelSize: Theme.fontSmall }
                }
            }
        }
    }
}
