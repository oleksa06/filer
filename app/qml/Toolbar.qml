import QtQuick
import Filer.Preview

Item {
    id: root
    required property Browser browser
    property alias mode: views.current
    signal modePicked(int mode)
    signal focusReleased()
    function editPath() { field.start(true) }
    function startSearch() { search.start() }
    height: Theme.toolbarHeight

    // The bar is also the title bar.
    DragHandler { target: null; onActiveChanged: if (active) root.Window.window.startSystemMove() }

    Row {
        id: nav
        x: Theme.gapM
        anchors.verticalCenter: parent.verticalCenter
        IconButton { icon: "back"; label: qsTr("Back"); enabled: root.browser.canGoBack; onClicked: root.browser.back() }
        IconButton {
            icon: "forward"; label: qsTr("Forward")
            enabled: root.browser.canGoForward
            onClicked: root.browser.forward()
        }
    }
    Crumbs {
        id: crumbs
        visible: !field.open && !search.open
        onEditWanted: field.start(false)
        anchors {
            left: nav.right; leftMargin: Theme.gapXs
            right: empty.visible ? empty.left : find.left; rightMargin: Theme.gapXs
            verticalCenter: parent.verticalCenter
        }
        browser: root.browser
    }
    PathField {
        id: field
        anchors.fill: crumbs
        browser: root.browser
        onClosed: root.focusReleased()
    }
    SearchField {
        id: search
        anchors { fill: crumbs; rightMargin: -find.width }
        visible: open && !field.open
        browser: root.browser
        onClosed: root.focusReleased()
        onListWanted: root.focusReleased()
    }
    TextButton {
        id: empty
        objectName: "emptyTrash"
        anchors { right: find.left; rightMargin: Theme.gapXs; verticalCenter: parent.verticalCenter }
        visible: root.browser.inTrash && !search.visible
        enabled: root.browser.model.count > 0 || root.browser.filter !== ""
        activeFocusOnTab: false
        text: qsTr("Empty Trash")
        onClicked: Operations.emptyTrash(root.browser)
    }
    IconButton {
        id: find
        anchors { right: views.left; rightMargin: Theme.gapM; verticalCenter: parent.verticalCenter }
        visible: !search.visible
        icon: "search"
        label: qsTr("Search")
        onClicked: root.startSearch()
    }
    Segmented {
        id: views
        anchors { right: parent.right; rightMargin: Theme.gapM; verticalCenter: parent.verticalCenter }
        icons: ["grid", "list", "compact"]
        labels: [qsTr("Grid"), qsTr("List"), qsTr("Compact")]
        onPicked: (i) => root.modePicked(i)
    }
}
