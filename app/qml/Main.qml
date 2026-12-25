pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

Window {
    id: win
    property int mode: 0
    property int iconSize: Theme.iconDefault
    readonly property Browser browser: tabs.current
    readonly property Item view: views.count ? views.itemAt(tabs.currentIndex) : null
    readonly property bool narrow: width < Theme.sidebarHidesBelow
    readonly property Tabs tabs: Tabs {}

    function zoom(steps) {
        iconSize = Math.max(Theme.iconMin, Math.min(Theme.iconMax, iconSize + steps * Theme.gapM))
    }
    function closeTab() {
        if (tabs.count > 1) tabs.close(tabs.currentIndex)
        else close()
    }
    function focusView() { if (view) view.forceActiveFocus() }

    // Plain assignments: a binding would chase its own tail.
    Component.onCompleted: {
        const size = Prefs.iconSize
        mode = Prefs.viewMode
        if (size) iconSize = size
        loaded = true
    }
    property bool loaded: false
    onModeChanged: if (loaded) Prefs.viewMode = mode
    onIconSizeChanged: if (loaded) Prefs.iconSize = iconSize
    onViewChanged: focusView()

    width: Theme.windowWidth
    height: Theme.windowHeight
    minimumWidth: Theme.windowMinWidth
    minimumHeight: Theme.windowMinHeight
    visible: true
    title: browser.title
    color: Theme.bg

    Sidebar {
        id: side
        browser: win.browser
        width: Theme.sidebarWidth
        height: parent.height
        x: win.narrow ? -width : 0
        visible: x > -width
        onLeaving: (path) => {
            overlay.release(path)
            win.tabs.leave(path)
        }
        onFocusReleased: win.focusView()
        onPasswordWanted: (title) => password.ask(title)
        onPasswordRefused: (text) => password.refuse(text)
        onOpened: password.close()
        onNotice: (text) => { password.close(); toast.show(text) }
        Behavior on x { NumberAnimation { duration: Theme.normal; easing.type: Theme.easing } }
    }
    Item {
        anchors { left: side.right; right: parent.right; top: parent.top; bottom: parent.bottom }
        Toolbar {
            id: bar
            objectName: "toolbar"
            width: parent.width
            browser: win.browser
            mode: win.mode
            onModePicked: (m) => win.mode = m
            onFocusReleased: win.focusView()
        }
        TabStrip {
            id: strip
            anchors { left: parent.left; right: parent.right; top: bar.bottom }
            tabs: win.tabs
        }
        Item {
            anchors { left: parent.left; right: parent.right; top: strip.bottom; bottom: status.top }
            Repeater {
                id: views
                model: win.tabs
                FolderView {
                    required property int index
                    anchors.fill: parent
                    visible: index === win.tabs.currentIndex
                    focus: visible
                    mode: win.mode
                    iconSize: win.iconSize
                    preview: overlay
                    onSideWanted: if (!win.narrow) side.takeFocus()
                    onTabWanted: (row) => win.tabs.addRow(browser, row)
                }
                onItemAdded: Qt.callLater(win.focusView)
            }
            Toast { id: toast }
            Connections {
                target: win.browser
                function onProblem(text) { toast.show(text) }
            }
        }
        StatusBar {
            id: status
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            browser: win.browser
            sizable: win.mode === 0
            iconSize: win.iconSize
            onIconSizePicked: (s) => win.iconSize = s
        }
    }

    PreviewOverlay { id: overlay; objectName: "preview"; anchors.fill: parent; view: win.view as FolderView }

    PasswordPrompt {
        id: password
        objectName: "password"
        anchors.fill: parent
        onAccepted: (text) => side.unlock(text)
        onClosed: win.focusView()
    }

    Shortcut { sequence: "Ctrl+1"; onActivated: win.mode = 0 }
    Shortcut { sequence: "Ctrl+2"; onActivated: win.mode = 1 }
    Shortcut { sequence: "Ctrl+3"; onActivated: win.mode = 2 }
    Shortcut { sequences: ["Ctrl++", "Ctrl+="]; onActivated: overlay.opened ? overlay.zoomBy(1) : win.zoom(1) }
    Shortcut { sequence: "Ctrl+-"; onActivated: overlay.opened ? overlay.zoomBy(-1) : win.zoom(-1) }
    Shortcut { sequence: "Ctrl+0"; onActivated: overlay.opened ? overlay.zoomFit() : win.iconSize = Theme.iconDefault }
    Shortcut { sequence: "Ctrl+C"; enabled: overlay.opened; onActivated: overlay.copy() }
    Shortcut { sequence: "Ctrl+A"; enabled: overlay.opened || (win.view !== null && win.view.activeFocus); onActivated: overlay.opened ? overlay.selectAll() : win.browser.selectAll() }
    Shortcut { sequence: "Ctrl+H"; onActivated: win.browser.showHidden = !win.browser.showHidden }
    Shortcut { sequence: "Ctrl+L"; onActivated: bar.editPath() }
    Shortcut { sequence: "Ctrl+F"; onActivated: { overlay.close(); bar.startSearch() } }
    Shortcut { sequence: "Ctrl+T"; onActivated: win.tabs.add() }
    Shortcut { sequence: "Ctrl+W"; onActivated: win.closeTab() }
    Shortcut { sequence: "Ctrl+Tab"; onActivated: win.tabs.next(1) }
    Shortcut { sequences: ["Ctrl+Shift+Tab", "Ctrl+Backtab"]; onActivated: win.tabs.next(-1) }
    Shortcut { sequence: "Ctrl+E"; onActivated: side.ejectCurrent() }
    Shortcut { sequence: "F5"; onActivated: win.browser.reload() }
    Shortcut { sequence: "Alt+Left"; onActivated: win.browser.back() }
    Shortcut { sequence: "Alt+Right"; onActivated: win.browser.forward() }
    Shortcut { sequence: "Alt+Up"; onActivated: win.browser.up() }
}
