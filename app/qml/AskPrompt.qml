import QtQuick
import Filer.Preview

// Yes or no, or only something to read. Questions that come meanwhile wait.
Prompt {
    id: root
    property var queue: []
    property var now: null  // { title, lines, action, alone, danger, then }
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
    function finish(agreed) {
        if (!opened) return
        opened = false
        const then = now.then
        if (agreed && then) then()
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
        TextButton {
            id: yes
            text: root.now ? root.now.action : ""
            strong: true
            danger: root.now !== null && !!root.now.danger
            onClicked: root.finish(true)
        }
    ]
}
