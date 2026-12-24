import QtQuick

Item {
    id: root
    required property Browser browser
    property alias mode: views.current
    signal modePicked(int mode)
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
        anchors {
            left: nav.right; leftMargin: Theme.gapXs
            right: views.left; rightMargin: Theme.gapM
            verticalCenter: parent.verticalCenter
        }
        browser: root.browser
    }
    Segmented {
        id: views
        anchors { right: parent.right; rightMargin: Theme.gapM; verticalCenter: parent.verticalCenter }
        icons: ["grid", "list", "compact"]
        labels: [qsTr("Grid"), qsTr("List"), qsTr("Compact")]
        onPicked: (i) => root.modePicked(i)
    }
}
