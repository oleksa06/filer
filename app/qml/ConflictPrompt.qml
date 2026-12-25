import QtQuick
import Filer.Preview

// A name is taken: what to do with the two files.
Prompt {
    id: root
    property var about: null  // see Operations::showConflict()
    readonly property bool folders: about !== null && about.folders
    signal answered(choice: int, forAll: bool)
    signal closed()

    function ask(question) {
        about = question
        if (!opened) all.checked = false
        opened = true
        main.forceActiveFocus()
    }
    function close() {
        if (!opened) return
        opened = false
        closed()
    }
    function answer(choice) {
        // Closed first: the next question may come at once and opens it again.
        const forAll = all.checked && all.visible
        opened = false
        answered(choice, forAll)
        if (!opened) closed()
    }

    glyph: "alert"
    title: about ? qsTr("“%1” already exists in “%2”").arg(about.name).arg(about.folder) : ""
    cardWidth: Theme.promptWidth
    onDismissed: answer(Operations.Cancel)

    component Side: Row {
        id: side
        property string label
        property var file: null
        width: parent ? parent.width : 0
        spacing: Theme.gapM
        FileIcon {
            id: icon
            size: Theme.promptIcon
            names: side.file ? side.file.icon : ""
            thumb: side.file ? side.file.thumb : ""
        }
        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - icon.width - parent.spacing
            Text {
                text: side.label
                color: Theme.text
                font { family: Theme.font; pixelSize: Theme.fontBody; weight: Font.Medium }
            }
            Text {
                width: parent.width
                text: side.file ? side.file.facts : ""
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.muted
                font { family: Theme.font; pixelSize: Theme.fontSmall }
            }
        }
    }
    Side { label: qsTr("Already there"); file: root.about ? root.about.there : null }
    Side { label: qsTr("New"); file: root.about ? root.about.coming : null }
    Text {
        width: parent.width
        readonly property string rest: root.about && root.about.forGood ? qsTr("There is no trash here: what is replaced is gone for good.")
                                                                       : qsTr("What is replaced goes to the trash.")
        text: root.folders ? qsTr("Merging keeps everything in both folders and asks about files that meet.") + " " + rest : rest
        wrapMode: Text.Wrap
        color: Theme.muted
        font { family: Theme.font; pixelSize: Theme.fontSmall }
    }
    CheckRow { id: all; objectName: "forAll"; visible: root.about !== null && root.about.several; text: qsTr("Do the same for all") }
    buttons: [
        TextButton { text: qsTr("Stop"); onClicked: root.answer(Operations.Cancel) },
        TextButton { text: qsTr("Skip"); onClicked: root.answer(Operations.Skip) },
        TextButton { text: qsTr("Keep Both"); onClicked: root.answer(Operations.KeepBoth) },
        TextButton { text: qsTr("Replace"); visible: root.folders; onClicked: root.answer(Operations.Replace) },
        TextButton {
            id: main
            text: root.folders ? qsTr("Merge") : qsTr("Replace")
            strong: true
            onClicked: root.answer(root.folders ? Operations.Merge : Operations.Replace)
        }
    ]
}
