import QtQuick
import QtMultimedia

// Loaded on first use: QtMultimedia is heavy and most sessions never need it.
Item {
    id: root
    required property PreviewLoader loader
    property bool active: true   // false while the preview closes
    readonly property size natural: {
        const s = player.metaData.value(MediaMetaData.Resolution)
        return s && s.width > 0 ? Qt.size(s.width, s.height) : Qt.size(0, 0)
    }
    onActiveChanged: if (!active) player.stop()

    function clock(ms) {
        const s = Math.floor(ms / 1000), h = Math.floor(s / 3600)
        const two = (n) => String(n).padStart(2, "0")
        return (h ? h + ":" + two(Math.floor(s / 60) % 60) : Math.floor(s / 60)) + ":" + two(s % 60)
    }
    function toggle() { player.playing ? player.pause() : player.play() }

    MediaPlayer {
        id: player
        source: root.active ? root.loader.media : ""
        audioOutput: AudioOutput {}
        videoOutput: root.loader.video ? screen : null
        autoPlay: true
    }
    VideoOutput {
        id: screen
        anchors { left: parent.left; right: parent.right; top: parent.top; bottom: controls.top }
        visible: root.loader.video
        MouseArea { anchors.fill: parent; onClicked: root.toggle() }
    }
    Row {
        visible: !root.loader.video
        anchors { left: parent.left; leftMargin: Theme.gapL; right: parent.right; top: parent.top; bottom: controls.top }
        spacing: Theme.gapL
        FileIcon { id: icon; anchors.verticalCenter: parent.verticalCenter; size: Theme.iconDefault; names: root.loader.iconName }
        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - icon.width - 2 * Theme.gapL
            spacing: Theme.gapXs
            Text {
                width: parent.width
                text: player.metaData.stringValue(MediaMetaData.Title) || root.loader.name
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.text
                font { family: Theme.font; pixelSize: Theme.fontTitle; weight: Font.DemiBold }
            }
            Text {
                width: parent.width
                text: player.metaData.stringValue(MediaMetaData.ContributingArtist) || root.loader.type
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: Theme.muted
                font { family: Theme.font; pixelSize: Theme.fontBody }
            }
        }
    }
    Text {
        anchors.centerIn: screen
        visible: player.error !== MediaPlayer.NoError
        width: parent.width - 2 * Theme.gapL
        text: player.errorString
        textFormat: Text.PlainText
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        color: Theme.danger
        font { family: Theme.font; pixelSize: Theme.fontBody }
    }
    Item {
        id: controls
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: Theme.gapS }
        height: Theme.control
        IconButton {
            id: play
            icon: player.playing ? "pause" : "play"
            label: player.playing ? qsTr("Pause") : qsTr("Play")
            onClicked: root.toggle()
        }
        Slider {
            anchors { left: play.right; right: time.left; margins: Theme.gapS; verticalCenter: parent.verticalCenter }
            to: Math.max(1, player.duration)
            value: player.position
            enabled: player.seekable
            onMoved: (v) => player.position = v
        }
        Text {
            id: time
            anchors { right: parent.right; rightMargin: Theme.gapS; verticalCenter: parent.verticalCenter }
            text: root.clock(player.position) + " / " + root.clock(player.duration)
            color: Theme.muted
            font { family: Theme.font; pixelSize: Theme.fontSmall; features: { "tnum": 1 } }
        }
    }
}
