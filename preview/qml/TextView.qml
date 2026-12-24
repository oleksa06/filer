pragma ComponentBehavior: Bound
import QtQuick

// Lines instead of one text object: only what is on screen gets laid out.
ListView {
    id: root
    required property PreviewLoader loader
    function scrollPage(step) {
        const max = originY + Math.max(0, contentHeight - height)
        contentY = Math.max(originY, Math.min(max, contentY + step * height * Theme.pageScroll))
    }

    model: loader.lines
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    bottomMargin: Theme.gapM
    reuseItems: true
    ScrollThumb.vertical: ScrollThumb {}

    delegate: Text {
        required property string display
        width: root.width
        leftPadding: Theme.gapL
        rightPadding: Theme.gapL
        text: display || " "
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: Theme.text
        font { family: Theme.mono; pixelSize: Theme.fontBody }
    }
    footer: Text {
        width: root.width
        visible: root.loader.truncated
        height: visible ? implicitHeight : 0
        padding: Theme.gapM
        horizontalAlignment: Text.AlignHCenter
        text: qsTr("Only the first 1 MB is shown")
        color: Theme.muted
        font { family: Theme.font; pixelSize: Theme.fontSmall }
    }
}
