import QtQuick
import Filer.Preview

// A short message: something did not work, or it did and can be taken back.
Rectangle {
    id: root
    property int record: 0  // of Operations, to undo
    property bool good: false
    signal undoWanted(record: int)
    function show(message) { put(message, false, 0) }
    function tell(message, record) { put(message, true, record) }
    function put(message, good, record) {
        root.good = good
        root.record = record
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
    enabled: opacity > 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: Theme.normal } }
    Accessible.role: Accessible.AlertMessage
    Accessible.name: label.text

    Row {
        id: row
        anchors.centerIn: parent
        spacing: Theme.gapS
        Icon { anchors.verticalCenter: parent.verticalCenter; name: root.good ? "check" : "alert"; color: root.good ? Theme.muted : Theme.danger }
        Text {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(implicitWidth, root.parent.width - 6 * Theme.gapL - (undo.visible ? undo.width : 0))
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            color: Theme.text
            font { family: Theme.font; pixelSize: Theme.fontBody }
        }
        TextButton {
            id: undo
            activeFocusOnTab: false  // Ctrl+Z does the same
            anchors.verticalCenter: parent.verticalCenter
            visible: root.record > 0
            height: Theme.compactRow
            text: qsTr("Undo")
            onClicked: { root.opacity = 0; root.undoWanted(root.record) }
        }
    }
    Timer { id: timer; interval: Theme.toastTime; onTriggered: root.opacity = 0 }
}
