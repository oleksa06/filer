pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

Rectangle {
    id: root
    required property Browser browser
    color: Theme.side

    DragHandler { target: null; onActiveChanged: if (active) root.Window.window.startSystemMove() }

    PlacesModel { id: places }
    ListView {
        anchors { fill: parent; leftMargin: Theme.gapS; rightMargin: Theme.gapS; topMargin: Theme.gapM }
        model: places
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height
        section.property: "section"
        section.delegate: Text {
            required property string section
            leftPadding: Theme.gapS
            topPadding: Theme.gapS
            bottomPadding: Theme.gapXs
            text: section
            textFormat: Text.PlainText
            color: Theme.muted
            font { family: Theme.font; pixelSize: Theme.fontSmall; weight: Font.Medium }
        }
        delegate: SidebarRow {
            required property int index
            required property string title
            required property string glyph
            required property var path
            width: ListView.view.width
            icon: glyph
            label: title
            active: places.indexOf(root.browser.location) === index
            onClicked: root.browser.open(path)
        }
    }
}
