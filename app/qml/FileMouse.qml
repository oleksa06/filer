import QtQuick

// Mouse behaviour shared by the three views.
MouseArea {
    required property Browser browser
    required property int row
    onPressed: browser.currentRow = row
    onDoubleClicked: browser.openRow(row)
}
