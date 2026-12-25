import QtQuick
import QtQuick.Shapes

// Line icons on a 24-unit grid.
Item {
    id: root
    property string name
    property color color: Theme.text
    property real size: Theme.glyph
    width: size
    height: size

    readonly property var paths: ({
        "back":     "M14.5 5.5 L8 12 L14.5 18.5",
        "forward":  "M9.5 5.5 L16 12 L9.5 18.5",
        "up":       "M6 14.5 L12 8.5 L18 14.5",
        "down":     "M6 9.5 L12 15.5 L18 9.5",
        "grid":     "M5 5 h5 v5 h-5 z M14 5 h5 v5 h-5 z M5 14 h5 v5 h-5 z M14 14 h5 v5 h-5 z",
        "list":     "M4.5 6.5 h15 M4.5 12 h15 M4.5 17.5 h15",
        "compact":  "M4.5 6.5 h6 M4.5 12 h6 M4.5 17.5 h6 M13.5 6.5 h6 M13.5 12 h6 M13.5 17.5 h6",
        "close":    "M6.5 6.5 L17.5 17.5 M17.5 6.5 L6.5 17.5",
        "plus":     "M12 5.5 v13 M5.5 12 h13",
        "check":    "M5.5 12.5 L10 17 L18.5 7.5",
        "open":     "M10 5.5 H5.5 V18.5 H18.5 V14 M13.5 5 H19 V10.5 M19 5 L11 13",
        "play":     "M8 5.5 L18.5 12 L8 18.5 z",
        "pause":    "M8.5 6 v12 M15.5 6 v12",
        "home":     "M4 11.5 L12 4.5 L20 11.5 M6 10 V19 H18 V10 M10 19 v-5 h4 v5",
        "desktop":  "M4 5.5 h16 v10.5 h-16 z M9 19.5 h6 M12 16 v3.5",
        "document": "M7 3.5 h7 l4 4 v13 h-11 z M14 3.5 v4 h4 M10 12.5 h5 M10 16 h5",
        "download": "M12 4.5 v10.5 M7.5 10.5 L12 15 L16.5 10.5 M5 19.5 h14",
        "image":    "M4 5 h16 v14 h-16 z M4 16 l4.5 -4.5 l4 4 l2.5 -2.5 l5 4.5 M15 8.5 a1 1 0 1 0 0.01 0",
        "music":    "M9 17.5 V6 l10 -2 V15.5 M6.5 15 a2.5 2.5 0 1 0 0.01 0 M16.5 13 a2.5 2.5 0 1 0 0.01 0",
        "video":    "M4 6.5 h11 v11 h-11 z M15 10.5 l5 -3 v9 l-5 -3",
        "folder":   "M3.5 6 h6 l2 2.5 h9 v10.5 h-17 z",
        "folderplus": "M3.5 6 h6 l2 2.5 h9 v10.5 h-17 z M12 11 v5.5 M9.2 13.75 h5.6",
        "search":   "M10.5 4.5 a6 6 0 1 0 0.01 0 M15 15 L19.5 19.5",
        "drive":    "M5 13 L7.5 5.5 h9 L19 13 M5 13 h14 v5.5 h-14 z M15.5 15.8 h0.01",
        "usb":      "M7 9.5 h10 v8 a2.5 2.5 0 0 1 -2.5 2.5 h-5 a2.5 2.5 0 0 1 -2.5 -2.5 z M9 9.5 V4 h6 v5.5 M11 6.7 h0.01 M13 6.7 h0.01",
        "cloud":    "M7.5 18.5 a4 4 0 0 1 -0.5 -8 a5.5 5.5 0 0 1 10.6 1 a3.6 3.6 0 0 1 -0.6 7 z",
        "server":   "M4.5 5 h15 v5.5 h-15 z M4.5 13.5 h15 v5.5 h-15 z M7.5 7.8 h0.01 M7.5 16.3 h0.01",
        "phone":    "M8 3.5 h8 a1.5 1.5 0 0 1 1.5 1.5 v14 a1.5 1.5 0 0 1 -1.5 1.5 h-8 a1.5 1.5 0 0 1 -1.5 -1.5 v-14 a1.5 1.5 0 0 1 1.5 -1.5 z M11 17.8 h2",
        "trash":    "M5 7 h14 M9.5 7 V4.5 h5 V7 M6.5 7 l1 12.5 h9 l1 -12.5 M10.3 10.5 v5.5 M13.7 10.5 v5.5",
        "copy":     "M8.5 8.5 h10.5 v11 h-10.5 z M15.5 8.5 V4.5 H5 V15.5 h3.5",
        "cut":      "M6.5 15.5 a2 2 0 1 0 0.01 0 M17.5 15.5 a2 2 0 1 0 0.01 0 M7.8 16 L16 4.5 M16.2 16 L8 4.5",
        "paste":    "M9.5 5.5 H6.5 v14 h11 v-14 h-3 M9.5 4 h5 v3.5 h-5 z",
        "pencil":   "M5 19 l1 -4 L16 5 l3 3 L9 18 z M14 7 l3 3",
        "undo":     "M8.5 5.5 L4.5 9.5 L8.5 13.5 M4.5 9.5 h9.5 a4.5 4.5 0 0 1 0 9 h-4",
        "extract":  "M4.5 5 h15 v4 h-15 z M6 9 v10.5 h12 V9 M12 11 v5.5 M9.6 14.3 L12 16.7 L14.4 14.3",
        "archive":  "M4.5 5 h15 v4 h-15 z M6 9 v10.5 h12 V9 M10 12.5 h4",
        "eject":    "M12 6 L18.5 13.5 h-13 z M5.5 17.5 h13",
        "save":     "M5 5 h11 l3 3 v11 h-14 z M8.5 5 v4.5 h6 V5 M8 19 v-5.5 h8 V19",
        "eye":      "M3.5 12 Q12 2.5 20.5 12 Q12 21.5 3.5 12 z M12 9.5 a2.5 2.5 0 1 0 0.01 0",
        "eyeoff":   "M3.5 12 Q12 2.5 20.5 12 Q12 21.5 3.5 12 z M12 9.5 a2.5 2.5 0 1 0 0.01 0 M5 19 L19 5",
        "lock":     "M6.5 11 h11 v8.5 h-11 z M8.5 11 V8 a3.5 3.5 0 0 1 7 0 v3",
        "alert":    "M12 3.5 a8.5 8.5 0 1 0 0.01 0 M12 8 v5 M12 16 h0.01",
        "spinner":  "M12 4 a8 8 0 0 1 8 8"
    })

    Shape {
        width: 24
        height: 24
        scale: root.size / 24
        transformOrigin: Item.TopLeft
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: root.color
            strokeWidth: Theme.stroke * 24 / root.size
            fillColor: Theme.clear
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: root.paths[root.name] ?? "" }
        }
    }
}
