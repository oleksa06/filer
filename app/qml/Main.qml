import QtQuick

Window {
    id: win
    property int mode: 0
    property int iconSize: Theme.iconDefault
    readonly property alias browser: browser
    readonly property bool narrow: width < Theme.sidebarHidesBelow

    function zoom(steps) {
        iconSize = Math.max(Theme.iconMin, Math.min(Theme.iconMax, iconSize + steps * Theme.gapM))
    }

    width: Theme.windowWidth
    height: Theme.windowHeight
    minimumWidth: Theme.windowMinWidth
    minimumHeight: Theme.windowMinHeight
    visible: true
    title: browser.title
    color: Theme.bg

    Browser { id: browser }

    Sidebar {
        id: side
        browser: browser
        width: Theme.sidebarWidth
        height: parent.height
        x: win.narrow ? -width : 0
        visible: x > -width
        Behavior on x { NumberAnimation { duration: Theme.normal; easing.type: Theme.easing } }
    }
    Item {
        anchors { left: side.right; right: parent.right; top: parent.top; bottom: parent.bottom }
        Toolbar {
            id: bar
            width: parent.width
            browser: browser
            mode: win.mode
            onModePicked: (m) => win.mode = m
        }
        FolderView {
            id: folder
            anchors { left: parent.left; right: parent.right; top: bar.bottom; bottom: status.top }
            focus: true
            browser: browser
            mode: win.mode
            iconSize: win.iconSize
        }
        StatusBar {
            id: status
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            browser: browser
            sizable: win.mode === 0
            iconSize: win.iconSize
            onIconSizePicked: (s) => win.iconSize = s
        }
    }

    Shortcut { sequence: "Ctrl+1"; onActivated: win.mode = 0 }
    Shortcut { sequence: "Ctrl+2"; onActivated: win.mode = 1 }
    Shortcut { sequence: "Ctrl+3"; onActivated: win.mode = 2 }
    Shortcut { sequences: ["Ctrl++", "Ctrl+="]; onActivated: win.zoom(1) }
    Shortcut { sequence: "Ctrl+-"; onActivated: win.zoom(-1) }
    Shortcut { sequence: "Ctrl+0"; onActivated: win.iconSize = Theme.iconDefault }
    Shortcut { sequence: "Ctrl+H"; onActivated: browser.showHidden = !browser.showHidden }
    Shortcut { sequence: "Alt+Left"; onActivated: browser.back() }
    Shortcut { sequence: "Alt+Right"; onActivated: browser.forward() }
    Shortcut { sequence: "Alt+Up"; onActivated: browser.up() }
}
