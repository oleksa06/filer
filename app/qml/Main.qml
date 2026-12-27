pragma ComponentBehavior: Bound
import QtQuick
import Filer.Preview

Window {
    id: win
    property int mode: 0
    property int iconSize: Theme.iconDefault
    readonly property Browser browser: tabs.current
    readonly property FolderView view: views.count ? views.itemAt(tabs.currentIndex) as FolderView : null
    readonly property bool narrow: width < Theme.sidebarHidesBelow
    readonly property Tabs tabs: Tabs {}

    function zoom(steps) {
        iconSize = Math.max(Theme.iconMin, Math.min(Theme.iconMax, iconSize + steps * Theme.gapM))
    }
    function closeTab() {
        if (tabs.count > 1) tabs.close(tabs.currentIndex)
        else close()
    }
    // Shortcuts rest while a question is open.
    readonly property bool quiet: !password.opened && !secret.opened && !peek.opened && !packing.opened && !connecting.opened && !asking.opened && !conflict.opened
    readonly property bool free: quiet && !archivePane.opened && !overlay.editing  // keys belong to the text then
    // And those about files also while a name or a path is typed.
    readonly property bool onFiles: free && view !== null && view.activeFocus && !view.renaming
    Binding { target: Operations; property: "accepting"; value: win.free && !overlay.opened }
    property bool leaving: false
    onClosing: (e) => {
        if (leaving) return
        if (overlay.modified) {
            e.accepted = false
            if (quiet) overlay.finish(() => win.close())
            return
        }
        if (!Operations.busy) return
        e.accepted = false
        asking.ask({
            title: qsTr("Files are still being worked on"), lines: [qsTr("Closing stops it. What is not complete is removed, the originals stay.")],
            action: qsTr("Stop and Close"), then: () => { win.leaving = true; win.close() }
        })
    }
    // To save, one begins with the name, whatever else is still being built.
    property bool greeted: !Chooser.active || Chooser.mode !== Chooser.Save
    Timer { interval: Theme.quick; running: !win.greeted; onTriggered: win.greeted = true }
    function focusView() {
        if (archivePane.opened) return archivePane.takeFocus()
        if (!greeted) return chooser.focusName()
        if (overlay.editing) overlay.takeFocus(); else if (view) view.forceActiveFocus()
    }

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
    title: Chooser.active ? Chooser.title : archivePane.opened ? archivePane.title : browser.title
    color: Theme.bg

    Sidebar {
        id: side
        enabled: !archivePane.opened
        browser: win.browser
        width: Theme.sidebarWidth
        height: parent.height
        x: win.narrow ? -width : 0
        visible: x > -width
        reserved: !win.narrow && jobs.height ? jobs.height + 2 * Theme.gapS : 0
        onLeaving: (path) => {
            overlay.release(path)
            win.tabs.leave(path)
        }
        onFocusReleased: win.focusView()
        onPasswordWanted: (title, server) => password.ask(title, server)
        onConnectWanted: connecting.ask()
        onAdded: connecting.close()
        onAddFailed: (text) => connecting.refuse(text)
        onAsked: (question) => asking.ask(question)
        onPasswordRefused: (text, server) => {
            // Typed in the window of a new server, which is closed by now.
            if (server && !password.opened) password.ask(server, true)
            password.refuse(text)
        }
        onOpened: password.close()
        onNotice: (text) => { password.close(); toast.show(text) }
        Behavior on x { NumberAnimation { duration: Theme.normal; easing.type: Theme.easing } }
    }
    Item {
        enabled: !archivePane.opened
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
                    onCancelled: win.close()
                    onSideWanted: if (!win.narrow) side.takeFocus()
                    onTabWanted: (row) => win.tabs.addRow(browser, row)
                }
                onItemAdded: Qt.callLater(win.focusView)
            }
            Toast { id: toast; objectName: "toast"; onUndoWanted: (record) => Operations.undo(win.browser, record) }
            Connections {
                target: win.browser
                function onProblem(text) { toast.show(text) }
                function onArchiveWanted(path) {
                    if (overlay.opened) overlay.close()
                    archivePane.open(path)
                }
                function onFileWanted() { chooser.submit() }
            }
        }
        StatusBar {
            id: status
            anchors { left: parent.left; right: parent.right; bottom: chooser.top }
            browser: win.browser
            sizable: win.mode === 0
            iconSize: win.iconSize
            onIconSizePicked: (s) => win.iconSize = s
        }
        ChooserBar {
            id: chooser
            objectName: "chooser"
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            visible: Chooser.active
            height: visible ? Theme.toolbarHeight : 0
            browser: win.browser
            onCancelled: win.close()
        }
    }

    ArchivePane {
        id: archivePane
        objectName: "archivePane"
        browser: win.browser
        available: win.quiet
        onClosed: win.focusView()
    }

    JobCards {
        id: jobs
        objectName: "jobs"
        x: win.narrow ? parent.width - width - Theme.gapS : Theme.gapS
        y: parent.height - height - Theme.gapS - (win.narrow ? Theme.statusHeight : 0)
        width: (win.narrow ? Theme.noteWidth : Theme.sidebarWidth) - 2 * Theme.gapS
    }

    PreviewOverlay {
        id: overlay
        objectName: "preview"
        anchors.fill: parent
        view: win.view
        onAsked: (question) => asking.ask(question)
        onReleased: win.focusView()
        onUnlockWanted: (title) => peek.ask(title)
        onUnlocked: (ok) => { if (ok) peek.close(); else peek.refuse(qsTr("This password did not fit, or the archive is damaged")) }
    }
    // Of an archive that is only looked at.
    PasswordPrompt {
        id: peek
        objectName: "peek"
        onAccepted: (text) => overlay.unlock(text)
        onClosed: win.focusView()
    }

    PasswordPrompt {
        id: password
        objectName: "password"
        onAccepted: (text) => side.unlock(text)
        onClosed: win.focusView()
    }

    // Of an archive.
    PasswordPrompt {
        id: secret
        objectName: "secret"
        onAccepted: (text) => { Operations.unlock(text); close() }
        onClosed: { Operations.leaveLocked(); win.focusView() }
    }
    PackPrompt { id: packing; objectName: "packing"; onClosed: win.focusView() }
    ConnectPrompt {
        id: connecting
        objectName: "connecting"
        freeName: (wanted) => side.model.freeName(wanted)
        onCloudWanted: (name, type) => side.model.addCloud(name, type)
        onServerWanted: (name, type, address, user, password) => side.model.addServer(name, type, address, user, password)
        onCancelled: side.model.cancelAdd()
        onClosed: win.focusView()
    }
    AskPrompt { id: asking; objectName: "asking"; onClosed: win.focusView() }
    ConflictPrompt {
        id: conflict
        objectName: "conflict"
        onAnswered: (choice, forAll) => Operations.answer(choice, forAll)
        onClosed: win.focusView()
    }
    Connections {
        target: Chooser
        function onFinished() { win.close() }
        function onFilterChanged() { win.tabs.applyShowOnly() }
        function onRefused(text) { toast.show(text) }
        function onWantsReplace(name, folder) {
            asking.ask({
                title: qsTr("“%1” already exists in “%2”").arg(name).arg(folder), lines: [qsTr("Saving replaces what is in it now.")],
                action: qsTr("Replace"), danger: true, then: () => Chooser.replace()
            })
        }
    }
    Connections {
        target: Operations
        function onNotice(text) { if (!archivePane.opened) toast.show(text) }
        function onDone(text, record) { toast.tell(text, record) }
        function onFailed(title, lines) { asking.ask({ title: title, lines: lines, action: qsTr("Close"), alone: true }) }
        function onWantsConsent(title, text, action) {
            asking.ask({ title: title, lines: [text], action: action, danger: true, then: () => Operations.consent() })
        }
        function onPasswordWanted(title, again) {
            secret.ask(title)
            if (again) secret.problem = qsTr("This password did not fit, or the archive is damaged")
        }
        function onPackWanted(title, name) { packing.ask(title, name) }
        function onConflict(about) { conflict.ask(about) }
        function onConflictGone() { conflict.close() }
    }

    Shortcut { sequence: "Ctrl+1"; enabled: win.free; onActivated: win.mode = 0 }
    Shortcut { sequence: "Ctrl+2"; enabled: win.free; onActivated: win.mode = 1 }
    Shortcut { sequence: "Ctrl+3"; enabled: win.free; onActivated: win.mode = 2 }
    Shortcut { sequences: ["Ctrl++", "Ctrl+="]; enabled: win.free; onActivated: overlay.opened ? overlay.zoomBy(1) : win.zoom(1) }
    Shortcut { sequence: "Ctrl+-"; enabled: win.free; onActivated: overlay.opened ? overlay.zoomBy(-1) : win.zoom(-1) }
    Shortcut { sequence: "Ctrl+0"; enabled: win.free; onActivated: overlay.opened ? overlay.zoomFit() : win.iconSize = Theme.iconDefault }
    Shortcut { sequence: "Ctrl+C"; enabled: win.free && overlay.opened || win.onFiles; onActivated: overlay.opened ? overlay.copy() : Operations.copy(win.browser) }
    Shortcut { sequence: "Ctrl+X"; enabled: win.onFiles && !overlay.opened; onActivated: Operations.copy(win.browser, true) }
    Shortcut { sequence: "Ctrl+V"; enabled: win.onFiles && !overlay.opened; autoRepeat: false; onActivated: Operations.paste(win.browser) }
    Shortcut { sequence: "Ctrl+Z"; enabled: win.onFiles; autoRepeat: false; onActivated: Operations.undo(win.browser) }
    Shortcut { sequence: "Delete"; enabled: win.onFiles; autoRepeat: false; onActivated: Operations.trash(win.browser) }
    Shortcut { sequence: "Shift+Delete"; enabled: win.onFiles; autoRepeat: false; onActivated: Operations.remove(win.browser) }
    Shortcut { sequence: "F4"; enabled: win.free && overlay.opened; onActivated: overlay.edit() }
    Shortcut { sequence: "Ctrl+S"; enabled: win.quiet && overlay.editing; autoRepeat: false; onActivated: overlay.save() }
    Shortcut { sequence: "Escape"; enabled: win.quiet && overlay.editing; onActivated: overlay.finish(null) }
    Shortcut { sequence: "F2"; enabled: win.onFiles && !overlay.opened; onActivated: win.view.renameCurrent() }
    Shortcut { sequence: "Ctrl+Shift+N"; enabled: win.onFiles && !overlay.opened; autoRepeat: false; onActivated: Operations.newFolder(win.browser) }
    Shortcut { sequence: "Ctrl+A"; enabled: win.free && overlay.opened || win.onFiles; onActivated: overlay.opened ? overlay.selectAll() : win.browser.selectAll() }
    Shortcut { sequence: "Ctrl+H"; enabled: win.free; onActivated: win.browser.showHidden = !win.browser.showHidden }
    Shortcut { sequence: "Ctrl+L"; enabled: win.free; onActivated: bar.editPath() }
    Shortcut { sequence: "Ctrl+F"; enabled: win.free; onActivated: { overlay.close(); bar.startSearch() } }
    Shortcut { sequence: "Ctrl+T"; enabled: win.free; onActivated: win.tabs.add() }
    Shortcut { sequence: "Ctrl+W"; enabled: win.free; onActivated: win.closeTab() }
    Shortcut { sequence: "Ctrl+Tab"; enabled: win.free; onActivated: win.tabs.next(1) }
    Shortcut { sequences: ["Ctrl+Shift+Tab", "Ctrl+Backtab"]; enabled: win.free; onActivated: win.tabs.next(-1) }
    Shortcut { sequence: "Ctrl+E"; enabled: win.free; onActivated: side.ejectCurrent() }
    Shortcut { sequence: "F5"; enabled: win.free; onActivated: win.browser.reload() }
    Shortcut { sequence: "Alt+Left"; enabled: win.free; onActivated: win.browser.back() }
    Shortcut { sequence: "Alt+Right"; enabled: win.free; onActivated: win.browser.forward() }
    Shortcut { sequence: "Alt+Up"; enabled: win.free; onActivated: win.browser.up() }
}
