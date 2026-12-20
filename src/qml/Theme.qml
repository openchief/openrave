pragma Singleton
import QtQuick

// Design tokens from the dist-css reference (dark dashboard concept). Use roles, not raw grays, in screens.
QtObject {
    // Palette (--c-* in style.css)
    readonly property color gray900: "#000000"
    readonly property color gray800: "#1f1f1f"
    readonly property color gray700: "#2e2e2e"
    readonly property color gray600: "#313131"
    readonly property color gray500: "#969593"
    readonly property color gray400: "#a6a6a6"
    readonly property color gray300: "#bdbbb7"
    readonly property color gray200: "#f1f1f1"
    readonly property color gray100: "#ffffff"
    readonly property color green500: "#45ffbc"
    readonly property color olive500: "#e3ffa8"

    // Roles
    readonly property color page: gray900
    readonly property color surface: gray800
    readonly property color control: gray700
    readonly property color controlHover: gray600
    readonly property color divider: gray600
    readonly property color textPrimary: gray100
    readonly property color textSecondary: gray200
    readonly property color textTertiary: gray500
    readonly property color accent: green500
    readonly property color onAccent: gray900
    readonly property color focusRing: gray300
    readonly property color danger: "#ff8a80" // not in the reference; errors need a color of their own

    // Type: Be Vietnam Pro, falling back to the system font until it is bundled
    readonly property string fontFamily: "Be Vietnam Pro"
    readonly property int fontBody: 14
    readonly property int fontSmall: 12
    readonly property int fontTitle: 24 // h2: 1.5rem
    readonly property int fontDisplay: 32

    // Shape and motion
    readonly property int radiusButton: 6
    readonly property int radiusTile: 8
    readonly property int iconButton: 32
    readonly property int iconButtonLarge: 42
    readonly property int duration: 250 // 0.25s ease
    readonly property int easing: Easing.OutQuad
}
