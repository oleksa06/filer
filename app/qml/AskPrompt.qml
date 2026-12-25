import QtQuick
import Filer.Preview

// Yes or no, or only something to read. Questions that come meanwhile wait.
Prompt {
    id: root
    property var queue: []
    property var now: null  // { title, lines, action, alone, danger, then, other, otherThen }
    signal closed()

    function ask(question) {
        queue.push(question)
        if (!opened) next()
    }
    function next() {
        now = queue.shift() ?? now
        opened = true
        yes.forceActiveFocus()
    }
    function finish(agreed, other) {
        if (!opened) return
        opened = false
        const then = other ? now.otherThen : agreed ? now.then : null
        if (then) then()
        if (queue.length) next()
        else closed()
    }

    glyph: "alert"
    title: now ? now.title : ""
    cardWidth: now && now.alone ? Theme.promptWidth : Theme.noteWidth
    onDismissed: finish(false)

    Repeater {
        model: root.now ? root.now.lines : []
        Text {
            required property string modelData
            width: parent ? parent.width : 0
            text: modelData
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
            color: Theme.muted
            font { family: Theme.font; pixelSize: Theme.fontBody }
        }
    }
    buttons: [
        TextButton { text: qsTr("Cancel"); visible: !(root.now && root.now.alone); onClicked: root.finish(false) },
        TextButton { objectName: "otherAnswer"; visible: !!(root.now && root.now.other); text: visible ? root.now.other : ""; onClicked: root.finish(false, true) },
        TextButton {
            id: yes
            text: root.now ? root.now.action : ""
            strong: true
            danger: root.now !== null && !!root.now.danger
            onClicked: root.finish(true)
        }
    ]
}
