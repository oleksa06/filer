import QtQuick
import Filer.Preview

// Mouse behaviour shared by the three views.
MouseArea {
    id: root
    required property Browser browser
    required property RubberBand band
    required property int row
    property real grip: width  // up to here it is the file, further right it is free space
    property bool later        // one of several was pressed: they stay together until it is a click
    signal menuWanted()
    signal tabWanted()
    signal focusWanted()
    acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
    onPressed: (e) => {
        focusWanted()
        band.onFile = e.x <= grip
        band.row = row
        band.modifiers = e.modifiers
        const several = browser.selectedCount > 1 && browser.isSelected(row, 0)
        const shift = e.modifiers & Qt.ShiftModifier, ctrl = e.modifiers & Qt.ControlModifier
        later = false
        if (e.button === Qt.RightButton) {
            if (!several) browser.currentRow = row
            menuWanted()
        } else if (e.button === Qt.MiddleButton) browser.currentRow = row
        else if (shift) browser.choose(row, ctrl ? Browser.ExtendMore : Browser.Extend)
        else if (ctrl) browser.choose(row, Browser.Toggle)
        else if (several) later = true
        else browser.currentRow = row
    }
    onClicked: (e) => {
        if (e.button === Qt.MiddleButton) tabWanted()
        else if (later) browser.currentRow = row
    }
    onDoubleClicked: (e) => { if (e.button === Qt.LeftButton && !(e.modifiers & (Qt.ShiftModifier | Qt.ControlModifier))) browser.openRow(row) }
}
