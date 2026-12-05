import QtQuick
import QtQuick.Controls
import UsdStudio 1.0
import "."

// Central 3D viewer of the main window (loaded into the QQuickWidget).
// The Hydra viewport fills the whole area; any Qt Quick UI (buttons, combos,
// panels) is simply declared after it and layered on top - overlay items get
// their own mouse events before the viewport's navigation MouseArea sees them.
Item {
    id: root

    HydraViewportItem {
        id: viewport
        anchors.fill: parent

        // Camera navigation for the whole viewport area (Unreal-style:
        // LMB turn/dolly + click select, MMB pan, RMB fly + WASD/QE +
        // context menu).
        ViewportNavigation {
            anchors.fill: parent
            viewportItem: viewport
        }
    }

    // ---- Overlay UI (examples; add your own items here) ----

    ToolBar {
        id: overlay
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: 36
        // Semi-transparent so the 3D image stays visible behind the controls.
        background: Rectangle { color: "#66202024" }

        Row {
            anchors.left: parent.left
            anchors.leftMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8

            ComboBox {
                id: rendererBox
                model: viewport.rendererNames
                onActivated: (index) => viewport.setRendererId(viewport.rendererIds[index])
                Component.onCompleted: {
                    for (let i = 0; i < viewport.rendererIds.length; ++i)
                        if (viewport.rendererIds[i] === "HdStormRendererPlugin")
                            currentIndex = i
                }
            }

            Button {
                text: qsTr("Frame")
                onClicked: viewport.frameView()
            }
        }

        Row {
            anchors.right: parent.right
            anchors.rightMargin: 8
            anchors.verticalCenter: parent.verticalCenter
            spacing: 6

            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: viewport.rendererWarning.length > 0
                      ? viewport.rendererWarning
                      : viewport.rendererName +
                        (viewport.converged ? qsTr(" — converged") : qsTr(" — rendering…"))
                color: viewport.rendererWarning.length > 0 ? "#e07050" : "#c8c8c8"
                font.pixelSize: 11
            }
            Rectangle {
                width: 10; height: 10; radius: 5
                anchors.verticalCenter: parent.verticalCenter
                color: viewport.converged ? "#4caf50" : "#e0a530"
            }
        }
    }

    Text {
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 4
        anchors.horizontalCenter: parent.horizontalCenter
        text: qsTr("LMB turn/dolly (wheel = speed)   MMB pan   RMB fly (hold + WASD, Q/E up/down)   RMB click menu   wheel dolly   F frame")
        color: "#888888"
        font.pixelSize: 10
    }
}
