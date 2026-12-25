pragma Singleton
import QtQuick

// Design tokens of the app family. Components hold no colours, sizes or
// durations of their own: everything comes from here.
QtObject {
    id: root
    readonly property var p: PaletteSource.colors

    // colours
    readonly property bool dark: !p.light
    readonly property color bg: p.bg             // content
    readonly property color side: p.side         // sidebar
    readonly property color raised: p.raised     // controls and popups above content
    readonly property color text: p.text
    readonly property color muted: p.muted
    readonly property color accent: p.accent
    readonly property color accentInk: p.accentInk
    readonly property color selected: p.selected // selected file
    readonly property color danger: p.danger
    readonly property color hover: p.hover
    readonly property color pressed: p.pressed   // also the active sidebar row
    readonly property color line: p.line
    readonly property color thumb: p.thumb
    readonly property color clear: "transparent"
    readonly property color scrim: Qt.rgba(0, 0, 0, dark ? 0.45 : 0.25)  // behind the preview
    readonly property color band: Qt.alpha(accent, 0.14)      // the frame that selects files
    readonly property color bandEdge: Qt.alpha(accent, 0.55)
    // Selected text on paper: the accent, dark enough to be seen on white.
    readonly property color paperMark: Qt.hsla(Math.max(0, accent.hslHue), accent.hslSaturation, Math.min(accent.hslLightness, 0.45), 0.35)
    readonly property color paper: "#ffffff"     // PDF pages
    readonly property real dimmed: 0.5           // hidden files, broken links
    readonly property real disabled: 0.35

    // type
    readonly property string font: "SF Pro Text"
    readonly property string mono: "JetBrains Mono"
    readonly property int fontSmall: 12
    readonly property int fontBody: 13
    readonly property int fontTitle: 15
    readonly property int fontLarge: 20
    readonly property real lineTight: 1.05

    // spacing
    readonly property int gapXs: 4
    readonly property int gapS: 8
    readonly property int gapM: 12
    readonly property int gapL: 20

    // shape
    readonly property int radiusS: 5
    readonly property int radiusM: 8
    readonly property int radiusL: 12

    // controls
    readonly property int control: 30            // height of buttons and fields
    readonly property int glyph: 17              // line icons in controls
    readonly property int glyphLarge: 44         // line icons in empty states
    readonly property real stroke: 1.6
    readonly property int hairline: 1
    readonly property int focusRing: 2
    readonly property int thumbWidth: 6
    readonly property int thumbMin: 36
    readonly property int knob: 14
    readonly property int track: 3

    // window
    readonly property int windowWidth: 1227
    readonly property int windowHeight: 762
    readonly property int windowMinWidth: 420
    readonly property int windowMinHeight: 320
    readonly property int sidebarWidth: 208
    readonly property int sidebarHidesBelow: 700
    readonly property int toolbarHeight: 52
    readonly property int statusHeight: 32
    readonly property int tabHeight: 28
    readonly property int menuWidth: 220
    readonly property int menuRow: 28
    readonly property int menuMaxHeight: 460
    readonly property int noteWidth: 340
    readonly property int promptWidth: 470
    readonly property int promptIcon: 48
    readonly property int sliderWidth: 110

    // rows and tiles
    readonly property int rowHeight: 32
    readonly property int rowIcon: 20
    readonly property int headerHeight: 28
    readonly property int compactRow: 26
    readonly property int compactIcon: 16
    readonly property int compactColumn: 250
    readonly property int columnDate: 170
    readonly property int columnSize: 90
    readonly property int columnKind: 170
    readonly property int hideKindBelow: 760
    readonly property int hideDateBelow: 520
    readonly property real nameShare: 0.65       // of a row, beside the place of a search result
    readonly property int tilePad: 8             // around the icon, inside its backing
    readonly property int tileText: 36           // two lines of a name
    readonly property int tileMinWidth: 104
    readonly property int tileSide: 28           // free space beside the icon
    readonly property int iconMin: 32
    readonly property int iconMax: 256
    readonly property int iconDefault: 80
    readonly property var iconSteps: [32, 48, 64, 96, 128, 192, 256]

    // Icons are rendered at a few sizes and scaled between them, so dragging
    // the size slider does not render every SVG again on each pixel.
    function iconStep(size) {
        for (const s of iconSteps)
            if (s >= size) return s
        return iconMax
    }

    readonly property int thumbSmall: 128        // sizes of the shared thumbnail cache
    readonly property int thumbLarge: 256

    // preview
    readonly property int previewMargin: 28      // to the edges of the window
    readonly property int previewBar: 40
    readonly property int previewMinWidth: 320
    readonly property int previewEditHeight: 420 // room to write, also in a short text
    readonly property real tabStop: metrics.advanceWidth("    ")
    readonly property FontMetrics monoMetrics: FontMetrics { id: metrics; font { family: root.mono; pixelSize: root.fontBody } }
    readonly property int previewMinHeight: 160
    readonly property int previewPage: 820       // width of documents
    readonly property int previewArchive: 560    // width of what is in an archive
    readonly property int treeDepth: 8           // steps to the right, deeper folders stay there
    readonly property int previewCard: 460       // width of facts about a file
    readonly property int previewCardHeight: 210
    readonly property int previewIcon: 112
    readonly property size previewVideo: Qt.size(1280, 720)  // until the real size is known
    readonly property real previewShrink: 0.9
    readonly property real pageScroll: 0.9       // of the visible height, for Page Up and Down
    readonly property real zoomStep: 1.2         // per notch of the wheel
    readonly property real zoomLeast: 4          // even small pictures come this much closer
    readonly property real zoomPixel: 8          // the most screen pixels per pixel of a picture
    readonly property real zoomPage: 5           // the closest a PDF comes
    readonly property int dragScroll: 30         // ms between steps while a selection scrolls
    readonly property int factLabel: 72
    readonly property int monoLine: 18

    // motion
    readonly property int quick: 120
    readonly property int normal: 180
    readonly property int loadingDelay: 250      // do not flash a spinner for fast folders
    readonly property int spin: 900
    readonly property real bandScroll: 12        // per second, times the distance beyond the edge
    readonly property int dragEdge: 40           // of a view: files held there scroll it
    readonly property int dragIcon: 96           // the most the icon under the pointer takes
    readonly property int tabOpens: 600          // ms of holding files above it
    readonly property int thumbLinger: 700
    readonly property int toastTime: 4000
    readonly property int easing: Easing.OutCubic
}
