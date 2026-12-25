pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

Rectangle {
    id: root
    required property Browser browser
    color: Theme.side
    property real reserved: 0  // at the bottom, for the work under way
    signal focusReleased()
    function takeFocus() {
        list.currentIndex = Math.max(0, places.indexOf(browser.location))
        list.forceActiveFocus()
    }
    // The disk under the keyboard, or the one that holds the open folder.
    function ejectCurrent() { places.eject(list.activeFocus ? list.currentIndex : places.diskOf(browser.location)) }
    signal passwordWanted(title: string, server: bool)
    signal passwordRefused(text: string, server: string)
    signal opened()
    signal connectWanted()
    signal added()
    signal addFailed(text: string)
    signal asked(question: var)
    readonly property alias model: places
    function unlock(password) { places.unlock(password) }
    function askRemove(row, title) {
        if (!places.isRemovable(row)) return
        root.asked({
            title: qsTr("Remove the connection “%1”?").arg(title), lines: [qsTr("The files on the server stay as they are.")],
            action: qsTr("Remove"), danger: true, then: () => places.remove(title)
        })
    }
    signal leaving(path: var)       // a disk goes away: let go of it
    signal notice(text: string)

    DragHandler { target: null; onActiveChanged: if (active) root.Window.window.startSystemMove() }

    PlacesModel {
        id: places
        onReady: (path) => { root.opened(); root.browser.open(path) }
        onPasswordWanted: (title, server) => root.passwordWanted(title, server)
        onPasswordRefused: (text, server) => root.passwordRefused(text, server)
        onLeaving: (path) => root.leaving(path)
        onNotice: (text) => root.notice(text)
        onConnectWanted: root.connectWanted()
        onAdded: root.added()
        onAddFailed: (text) => root.addFailed(text)
        onHostUnknown: (title, print) => {
            root.opened()
            root.asked({
                title: qsTr("“%1” is new to this computer").arg(title),
                lines: [qsTr("Compare the fingerprint of its key, if you can. Later Filer notices when it changes."), print],
                action: qsTr("Trust and Connect"), then: () => places.trust()
            })
        }
    }
    ListView {
        id: list
        objectName: "places"
        Keys.onPressed: (e) => {
            e.accepted = true
            switch (e.key) {
            case Qt.Key_Up: decrementCurrentIndex(); break
            case Qt.Key_Down: incrementCurrentIndex(); break
            case Qt.Key_Home: currentIndex = 0; break
            case Qt.Key_End: currentIndex = count - 1; break
            case Qt.Key_Return:
            case Qt.Key_Enter:
            case Qt.Key_Space: root.focusReleased(); places.open(currentIndex); break
            case Qt.Key_Delete: root.askRemove(currentIndex, places.titleOf(currentIndex)); break
            case Qt.Key_Tab:
            case Qt.Key_Backtab:
            case Qt.Key_Right:
            case Qt.Key_Escape: root.focusReleased(); break
            default: e.accepted = false
            }
        }
        highlightFollowsCurrentItem: true
        highlightMoveDuration: 0
        anchors { fill: parent; leftMargin: Theme.gapS; rightMargin: Theme.gapS; topMargin: Theme.gapM; bottomMargin: root.reserved }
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
            required property bool removable
            width: ListView.view.width
            icon: glyph
            focused: ListView.view.activeFocus && ListView.isCurrentItem
            label: title
            faded: dim
            working: busy
            canEject: ejectable
            browser: root.browser
            target: path
            // Asked again when a disk gets or loses its folder.
            active: path !== undefined && places.indexOf(root.browser.location) === index
            onClicked: places.open(index)
            onEjectWanted: places.eject(index)
            atHand: removable
            onRemoveWanted: root.askRemove(index, title)
        }
    }
}
