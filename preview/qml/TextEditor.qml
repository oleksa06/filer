import QtQuick

// The text of a file, to be changed. Looks like TextView, so that nothing jumps.
Item {
    id: root
    required property TextDraft draft
    property int startLine: 0
    property int startColumn: 0
    property int topLine: 0
    readonly property bool modified: edit.textDocument.modified
    signal broken()  // the text would not survive

    function takeFocus() { edit.forceActiveFocus() }
    function firstLine() { return draft.lineAt(edit.positionAt(edit.leftPadding, flick.contentY + 1)) }
    function scrollBy(delta) { flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, flick.contentY + delta)) }
    function follow() {
        const at = edit.cursorRectangle
        if (at.y < flick.contentY) scrollBy(at.y - flick.contentY)
        else if (at.y + at.height > flick.contentY + flick.height) scrollBy(at.y + at.height - flick.contentY - flick.height)
    }
    Component.onCompleted: {
        edit.text = draft.text()
        if (!draft.begin(edit.textDocument)) return broken()
        edit.cursorPosition = draft.positionOf(startLine, startColumn)
        flick.contentY = Math.max(0, Math.min(flick.contentHeight - flick.height, edit.positionToRectangle(draft.positionOf(topLine, 0)).y))
        follow()
    }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        contentWidth: width
        contentHeight: Math.max(height, edit.height + Theme.gapM)
        boundsBehavior: Flickable.StopAtBounds
        ScrollThumb.vertical: ScrollThumb { parent: root; z: 1; anchors { right: parent.right; top: parent.top; bottom: parent.bottom } }

        TextEdit {
            id: edit
            objectName: "textEdit"
            width: flick.width
            height: Math.max(flick.height - Theme.gapM, implicitHeight)
            leftPadding: Theme.gapL
            rightPadding: Theme.gapL
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.Wrap
            selectByMouse: true
            persistentSelection: true
            tabStopDistance: Theme.tabStop
            color: Theme.text
            selectionColor: Theme.accent
            selectedTextColor: Theme.accentInk
            font { family: Theme.mono; pixelSize: Theme.fontBody }
            Accessible.name: qsTr("Text of the file")
            onCursorRectangleChanged: root.follow()
            Keys.onPressed: (e) => {
                switch (e.key) {
                case Qt.Key_Return:
                case Qt.Key_Enter:
                    // With Shift, Qt puts in a character that is no line end in a file.
                    if (e.modifiers !== Qt.ShiftModifier) return
                    edit.remove(edit.selectionStart, edit.selectionEnd)
                    edit.insert(edit.cursorPosition, "\n")
                    break
                case Qt.Key_PageUp:
                case Qt.Key_PageDown: {
                    const by = (e.key === Qt.Key_PageUp ? -1 : 1) * flick.height * Theme.pageScroll
                    const at = edit.positionAt(edit.cursorRectangle.x, edit.cursorRectangle.y + edit.cursorRectangle.height / 2 + by)
                    root.scrollBy(by)
                    if (e.modifiers & Qt.ShiftModifier) edit.moveCursorSelection(at)
                    else edit.cursorPosition = at
                    break
                }
                default: return
                }
                e.accepted = true
            }
        }
    }
}
