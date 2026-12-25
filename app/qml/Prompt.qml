import QtQuick
import Filer.Preview

// A question in the middle of the window. Everything behind it waits.
Item {
    id: root
    property bool opened: false
    property string glyph
    property string title
    property int cardWidth: Theme.noteWidth
    default property alias content: body.data
    property alias buttons: row.data  // left to right
    signal dismissed()                // Esc, or a click beside it

    // Tab and the arrows go round what is in the prompt, and never leave it. Shortcuts,
    // because Qt takes Tab before Keys of a parent see it.
    function stops(item) {
        let out = []
        for (const child of item.children)
            if (child.enabled && child.visible) out = out.concat(child.activeFocusOnTab ? [child] : stops(child))
        return out
    }
    function step(by) {
        const all = stops(column)
        const at = all.findIndex((i) => i.activeFocus)
        if (all.length) all[at < 0 ? 0 : (at + by + all.length) % all.length].forceActiveFocus(Qt.TabFocusReason)
    }
    Shortcut { sequence: "Tab"; enabled: root.opened; onActivated: root.step(1) }
    Shortcut { sequences: ["Shift+Tab", "Backtab"]; enabled: root.opened; onActivated: root.step(-1) }

    anchors.fill: parent
    visible: opened || opacity > 0  // at once: keys may come before the first frame
    enabled: opened  // a fading prompt must not take clicks
    opacity: opened ? 1 : 0
    Behavior on opacity { NumberAnimation { duration: Theme.quick } }
    Keys.onPressed: (e) => {
        e.accepted = true
        switch (e.key) {
        case Qt.Key_Escape: dismissed(); break
        case Qt.Key_Right: step(1); break
        case Qt.Key_Left: step(-1); break
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Theme.scrim
        MouseArea {
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.AllButtons
            onClicked: root.dismissed()
            onWheel: (e) => { e.accepted = true }
        }
    }
    Rectangle {
        anchors.centerIn: parent
        width: Math.min(parent.width - 2 * Theme.gapL, root.cardWidth)
        height: column.height + 2 * Theme.gapL
        radius: Theme.radiusL
        color: Theme.raised
        border { width: Theme.hairline; color: Theme.line }
        Accessible.role: Accessible.Dialog
        Accessible.name: root.title
        MouseArea { anchors.fill: parent; acceptedButtons: Qt.AllButtons }

        Column {
            id: column
            x: Theme.gapL
            y: Theme.gapL
            width: parent.width - 2 * Theme.gapL
            spacing: Theme.gapM
            Row {
                width: parent.width
                spacing: Theme.gapS
                Icon { id: sign; name: root.glyph; visible: name !== ""; y: (heading.firstLine - height) / 2 }
                Text {
                    id: heading
                    readonly property real firstLine: metrics.height
                    FontMetrics { id: metrics; font: heading.font }
                    width: parent.width - (sign.visible ? sign.width + parent.spacing : 0)
                    text: root.title
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    maximumLineCount: 3
                    elide: Text.ElideRight
                    color: Theme.text
                    font { family: Theme.font; pixelSize: Theme.fontTitle; weight: Font.DemiBold }
                }
            }
            Column { id: body; width: parent.width; spacing: Theme.gapS }
            Row { id: row; anchors.right: parent.right; spacing: Theme.gapS }
        }
    }
}
