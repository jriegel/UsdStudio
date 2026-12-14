import QtQuick
import QtQuick.Controls

// Unreal-5-style viewport navigation, shared by Default.qml and Viewer.qml:
//  * LMB click ......... pick the prim under the cursor and make it the
//                        selection (Ctrl/Shift held toggles it in the
//                        current multi-selection instead)
//  * LMB drag .......... turn the camera left/right about its own eye
//                        (like turning your head - the eye never orbits
//                        the scene); vertical motion dollies
//                        forward/backward, the wheel scales the speed
//  * MMB drag .......... pan left/right and up/down
//  * RMB click ......... selection + context menu (menu items are dummies
//                        until picking is implemented)
//  * RMB drag .......... fly: look and fly in the direction of the motion
//  * RMB + WASD/QE ..... free flight while the right button is held:
//                        W/S forward/backward along the view, A/D strafe,
//                        Q/E world Z down/up (Z-up); wheel scales speed
//  * wheel ............. dolly in/out (or flight speed while dragging)
//  * F ................. frame the whole stage
MouseArea {
    id: nav

    // HydraViewportItem to drive. Set by the hosting QML.
    property var viewportItem: null
    // Wheel-adjustable movement speed shared by dolly (LMB) and fly (RMB).
    property real dollySpeed: 1.0

    focus: true
    acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton

    property point pressPt
    property point lastPt
    property bool dragging: false
    property int pressedButton: Qt.NoButton
    readonly property real dragThreshold: 4 // px before a press becomes a drag

    // WASD/QE flight state (only applied while the right button is held).
    property bool flyFwd: false
    property bool flyBack: false
    property bool flyLeft: false
    property bool flyRight: false
    property bool flyUp: false
    property bool flyDown: false

    function resetFlyKeys() {
        flyFwd = flyBack = flyLeft = flyRight = flyUp = flyDown = false
        flyTimer.stop()
    }

    // Key repeat from the OS is unreliable for held movement keys, so the
    // held keys are sampled on a ~60 Hz timer while RMB is down.
    Timer {
        id: flyTimer
        interval: 16
        repeat: true
        onTriggered: {
            if (!nav.pressed || nav.pressedButton !== Qt.RightButton
                || !viewportItem) {
                flyTimer.stop()
                return
            }
            const f = (nav.flyFwd ? 1 : 0) - (nav.flyBack ? 1 : 0)
            const s = (nav.flyRight ? 1 : 0) - (nav.flyLeft ? 1 : 0)
            const u = (nav.flyUp ? 1 : 0) - (nav.flyDown ? 1 : 0)
            if (f !== 0 || s !== 0 || u !== 0)
                viewportItem.flyMove(f, s, u, nav.dollySpeed)
        }
    }

    Menu {
        id: contextMenu
        // Dummy menu: selection/picking actions land with the next step.
        MenuItem { text: qsTr("Select Here") }
        MenuItem { text: qsTr("Frame Selection") }
        MenuSeparator {}
        MenuItem { text: qsTr("Properties") }
    }

    onPressed: (mouse) => {
        pressPt = Qt.point(mouse.x, mouse.y)
        lastPt = pressPt
        pressedButton = mouse.button
        dragging = false
        if (viewportItem && mouse.button === Qt.RightButton) {
            flyTimer.start()
        }
    }

    onPositionChanged: (mouse) => {
        if (!pressed || !viewportItem)
            return
        const dx = mouse.x - lastPt.x
        const dy = mouse.y - lastPt.y
        lastPt = Qt.point(mouse.x, mouse.y)
        if (!dragging) {
            if (Math.abs(mouse.x - pressPt.x) <= dragThreshold
                && Math.abs(mouse.y - pressPt.y) <= dragThreshold)
                return
            dragging = true
        }
        // NB: mouse.button is Qt.NoButton during move events in Qt6 - the
        // button that grabbed the press is tracked in pressedButton.
        switch (pressedButton) {
        case Qt.LeftButton:
            viewportItem.rotateAndDolly(dx, dy, dollySpeed)
            break
        case Qt.MiddleButton:
            viewportItem.pan(dx, dy)
            break
        case Qt.RightButton:
            viewportItem.fly(dx, dy, dollySpeed)
            break
        }
    }

    onReleased: (mouse) => {
        if (!dragging) {
            if (mouse.button === Qt.RightButton) {
                // RMB selection + context menu at the cursor.
                contextMenu.popup(Math.max(0, Math.min(mouse.x, width - 8)),
                                  Math.max(0, Math.min(mouse.y, height - 8)))
            } else if (mouse.button === Qt.LeftButton && viewportItem) {
                // LMB click: pick the prim under the cursor. Ctrl/Shift
                // toggles it in the selection, a plain click replaces it.
                const append = (mouse.modifiers & (Qt.ControlModifier
                                                   | Qt.ShiftModifier)) !== 0
                viewportItem.pickAt(mouse.x, mouse.y, append)
            }
        }
        dragging = false
        resetFlyKeys()
    }

    onCanceled: resetFlyKeys()
    onActiveFocusChanged: if (!activeFocus)
        resetFlyKeys()

    onWheel: (wheel) => {
        const zoomIn = wheel.angleDelta.y > 0
        if (pressed && pressedButton === Qt.LeftButton) {
            // Wheel while LMB-dragging adjusts the dolly/fly speed.
            dollySpeed = Math.min(10.0, Math.max(0.05,
                                 dollySpeed * (zoomIn ? 1.25 : 0.8)))
        } else if (viewportItem) {
            viewportItem.dolly(zoomIn ? 1 / 1.15 : 1.15)
        }
        wheel.accepted = true
    }

    Keys.onPressed: (event) => {
        if (event.key === Qt.Key_F && viewportItem) {
            viewportItem.frameView()
            event.accepted = true
            return
        }
        // WASD/QE flight, active while the right mouse button is held.
        if (!(nav.pressed && nav.pressedButton === Qt.RightButton))
            return
        switch (event.key) {
        case Qt.Key_W: nav.flyFwd = true; break
        case Qt.Key_S: nav.flyBack = true; break
        case Qt.Key_A: nav.flyLeft = true; break
        case Qt.Key_D: nav.flyRight = true; break
        case Qt.Key_Q: nav.flyDown = true; break
        case Qt.Key_E: nav.flyUp = true; break
        default:
            return
        }
        event.accepted = true
        flyTimer.start()
    }

    Keys.onReleased: (event) => {
        switch (event.key) {
        case Qt.Key_W: nav.flyFwd = false; break
        case Qt.Key_S: nav.flyBack = false; break
        case Qt.Key_A: nav.flyLeft = false; break
        case Qt.Key_D: nav.flyRight = false; break
        case Qt.Key_Q: nav.flyDown = false; break
        case Qt.Key_E: nav.flyUp = false; break
        default:
            return
        }
        event.accepted = true
    }
}
