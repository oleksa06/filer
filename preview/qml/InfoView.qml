pragma ComponentBehavior: Bound
import QtQuick

// Icon and facts, for folders and for files without a preview of their own.
Item {
    id: root
    required property PreviewLoader loader

    FileIcon {
        id: icon
        anchors { left: parent.left; leftMargin: Theme.gapL; verticalCenter: parent.verticalCenter }
        size: Theme.previewIcon
        names: root.loader.iconName
    }
    Column {
        anchors {
            left: icon.right; leftMargin: Theme.gapL
            right: parent.right; rightMargin: Theme.gapL
            verticalCenter: parent.verticalCenter
        }
        spacing: Theme.gapXs

        component Fact: Item {
            id: fact
            property string label
            property string value
            width: parent.width
            height: visible ? words.height : 0
            visible: value !== ""
            Text {
                text: fact.label
                color: Theme.muted
                font { family: Theme.font; pixelSize: Theme.fontBody }
            }
            Text {
                id: words
                x: Theme.factLabel
                width: parent.width - x
                text: fact.value
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.text
                font { family: Theme.font; pixelSize: Theme.fontBody }
            }
        }
        Text {
            width: parent.width
            bottomPadding: Theme.gapXs
            text: root.loader.name
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            color: Theme.text
            font { family: Theme.font; pixelSize: Theme.fontTitle; weight: Font.DemiBold }
        }
        Fact { label: qsTr("Kind"); value: root.loader.type }
        Fact {
            readonly property bool counting: root.loader.kind === PreviewLoader.Folder && !root.loader.note
            label: qsTr("Size")
            value: root.loader.sizeText || (counting ? "…" : "")
        }
        Fact { label: qsTr("Contains"); value: root.loader.kind === PreviewLoader.Folder ? root.loader.details : "" }
        Fact { label: qsTr("Modified"); value: root.loader.modified }
        Fact { label: qsTr("Created"); value: root.loader.created }
        Text {
            width: parent.width
            topPadding: Theme.gapXs
            visible: text
            text: root.loader.note
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: root.loader.locked ? Theme.muted : Theme.danger
            font { family: Theme.font; pixelSize: Theme.fontBody }
        }
        TextButton {
            objectName: "unlockButton"
            visible: root.loader.locked
            activeFocusOnTab: false
            strong: true
            text: qsTr("Unlock…")
            onClicked: root.loader.unlockWanted()
        }
    }
}
