import QtQuick
import Filer.Preview

// One line to type in. A secret one shows dots, and what is behind them on request.
Rectangle {
    id: root
    property alias text: line.text
    property alias input: line
    property string hint
    property bool secret: false
    property string tail  // stands behind the text and cannot be changed
    property bool shown: false
    signal accepted()
    function clear() { line.clear(); shown = false }
    function focusInput() { line.forceActiveFocus() }

    width: parent ? parent.width : 0
    height: Theme.control
    radius: Theme.radiusM
    color: Theme.bg
    opacity: enabled ? 1 : Theme.disabled
    border { width: line.activeFocus ? Theme.focusRing : Theme.hairline; color: line.activeFocus ? Theme.accent : Theme.line }

    Text {
        anchors.fill: line
        visible: !line.text
        verticalAlignment: Text.AlignVCenter
        text: root.hint
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Theme.muted
        font: line.font
    }
    TextInput {
        id: line
        anchors { left: parent.left; right: end.left; top: parent.top; bottom: parent.bottom; leftMargin: Theme.gapS; rightMargin: Theme.gapXs }
        verticalAlignment: TextInput.AlignVCenter
        clip: true
        activeFocusOnTab: true
        selectByMouse: true
        echoMode: root.secret && !root.shown ? TextInput.Password : TextInput.Normal
        inputMethodHints: root.secret ? Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText | Qt.ImhNoAutoUppercase : Qt.ImhNone
        color: Theme.text
        selectionColor: Theme.accent
        selectedTextColor: Theme.accentInk
        font { family: Theme.font; pixelSize: Theme.fontBody }
        Accessible.name: root.hint
        onAccepted: root.accepted()
    }
    Row {
        id: end
        anchors { right: parent.right; rightMargin: root.tail ? Theme.gapS : 0; verticalCenter: parent.verticalCenter }
        Text {
            visible: root.tail !== ""
            text: root.tail
            textFormat: Text.PlainText
            color: Theme.muted
            font: line.font
        }
        IconButton {
            objectName: "eye"
            visible: root.secret && line.text !== ""
            icon: root.shown ? "eyeoff" : "eye"
            label: root.shown ? qsTr("Hide Password") : qsTr("Show Password")
            onClicked: { root.shown = !root.shown; line.forceActiveFocus() }
        }
    }
}
