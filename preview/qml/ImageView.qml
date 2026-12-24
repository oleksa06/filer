import QtQuick

Item {
    id: root
    required property PreviewLoader loader
    readonly property size natural: loader.imageSize
    readonly property real fit: Math.min(1, width / Math.max(1, natural.width), height / Math.max(1, natural.height))

    ImageItem {
        anchors.centerIn: parent
        width: root.natural.width * root.fit
        height: root.natural.height * root.fit
        image: root.loader.image
    }
}
