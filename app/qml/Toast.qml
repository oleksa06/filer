import QtQuick
import Filer.Preview

// A short message about something that did not work.
Rectangle {
    id: root
    function show(message) {
        label.text = message
        opacity = 1
        timer.restart()
    }

    anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: Theme.gapL * 2 }
    width: row.width + 2 * Theme.gapM
    height: Math.max(Theme.control, label.height + Theme.gapM) + Theme.gapXs
    radius: Theme.radiusL
    color: Theme.raised
    border { width: Theme.hairline; color: Theme.line }
    opacity: 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Theme.normal } }
    Accessible.role: Accessible.AlertMessage
    Accessible.name: label.text

    Row {
        id: row
        anchors.centerIn: parent
        spacing: Theme.gapS
        Icon { anchors.verticalCenter: parent.verticalCenter; name: "alert"; color: Theme.danger }
        Text {
            id: label
            width: Math.min(implicitWidth, root.parent.width - 6 * Theme.gapL)
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            color: Theme.text
            font { family: Theme.font; pixelSize: Theme.fontBody }
        }
    }
    Timer { id: timer; interval: Theme.toastTime; onTriggered: root.opacity = 0 }
}
