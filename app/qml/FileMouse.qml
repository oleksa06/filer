import QtQuick
import Filer.Preview

// Mouse behaviour shared by the three views.
MouseArea {
    id: root
    required property Browser browser
    required property int row
    signal menuWanted()
    signal tabWanted()
    signal focusWanted()
    acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
    onPressed: (e) => {
        focusWanted()
        browser.currentRow = row
        if (e.button === Qt.RightButton) menuWanted()
    }
    onClicked: (e) => { if (e.button === Qt.MiddleButton) tabWanted() }
    onDoubleClicked: (e) => { if (e.button === Qt.LeftButton) browser.openRow(row) }
}
