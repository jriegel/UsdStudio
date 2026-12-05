import QtQuick
import QtQuick.Controls
import QtQuick.Window
import UsdStudio 1.0
import "."

// Hydra viewport window (loaded by HydraViewerWindow; shown from C++ after
// the QVulkanInstance has been attached).
Window {
    id: win
    width: 1280
    height: 800
    visible: false   // C++ calls show() once the Vulkan instance is set
    title: qsTr("UsdStudio Hydra Viewer")
    color: "#1f1f24"

    HydraViewportItem {
        id: viewport
        anchors.fill: parent

        ViewportNavigation {
            anchors.fill: parent
            viewportItem: viewport
        }
    }

    // Overlay HUD: renderer selection + convergence indicator.
    Row {
        id: hud
        anchors.top: parent.top
        anchors.topMargin: 8
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 10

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

        Rectangle {
            width: 10; height: 10; radius: 5
            anchors.verticalCenter: parent.verticalCenter
            color: viewport.converged ? "#4caf50" : "#e0a530"
        }
    }

    Text {
        anchors.top: hud.bottom
        anchors.topMargin: 4
        anchors.horizontalCenter: parent.horizontalCenter
        text: (viewport.rendererWarning.length > 0 ? viewport.rendererWarning + "   " : "") +
              viewport.rendererName +
              (viewport.converged ? qsTr(" — converged") : qsTr(" — rendering…")) +
              qsTr("   (LMB rotate/dolly, MMB pan, RMB fly, RMB click menu, wheel dolly, F frame)")
        color: viewport.rendererWarning.length > 0 ? "#e07050" : "#c8c8c8"
        font.pixelSize: 11
    }
}
