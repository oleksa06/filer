pragma ComponentBehavior: Bound
import QtQuick

ListView {
    id: root
    required property PreviewLoader loader
    function scrollPage(step) {
        const max = originY + Math.max(0, contentHeight - height)
        contentY = Math.max(originY, Math.min(max, contentY + step * height * Theme.pageScroll))
    }
    readonly property PdfDocument document: loader.pdf
    onDocumentChanged: positionViewAtBeginning()

    model: document
    clip: true
    spacing: Theme.gapM
    leftMargin: Theme.gapM
    rightMargin: Theme.gapM
    bottomMargin: Theme.gapM
    boundsBehavior: Flickable.StopAtBounds
    cacheBuffer: Math.max(0, height)
    ScrollThumb.vertical: ScrollThumb {}

    // Pages are drawn when they come near the screen and dropped when they leave.
    delegate: Rectangle {
        id: sheet
        required property int index
        required property real ratio
        width: root.width - 2 * Theme.gapM
        height: Math.round(width * ratio)
        color: Theme.paper
        PdfPage {
            anchors.fill: parent
            document: root.document
            page: sheet.index
        }
    }
}
