pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

Rectangle {
    id: root
    required property Browser browser
    color: Theme.side
    signal leaving(path: var)       // a disk goes away: let go of it
    signal notice(text: string)

    DragHandler { target: null; onActiveChanged: if (active) root.Window.window.startSystemMove() }

    PlacesModel {
        id: places
        onReady: (path) => root.browser.open(path)
        onLeaving: (path) => root.leaving(path)
        onNotice: (text) => root.notice(text)
    }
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
            required property bool ejectable
            required property bool busy
            required property bool dim
            width: ListView.view.width
            icon: glyph
            label: title
            faded: dim
            working: busy
            canEject: ejectable
            // Asked again when a disk gets or loses its folder.
            active: path !== undefined && places.indexOf(root.browser.location) === index
            onClicked: places.open(index)
            onEjectWanted: places.eject(index)
        }
    }
}
