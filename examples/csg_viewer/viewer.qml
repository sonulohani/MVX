import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import MVX.QtQuick 1.0

Window {
    id: root
    width: 1000; height: 700; visible: true
    title: "MVX GPU CSG preview"
    color: "black"

    readonly property var modes: [
        { text: "Front", mode: MeshView.Front },
        { text: "Front and back", mode: MeshView.FrontAndBack },
        { text: "All layers", mode: MeshView.All }
    ]

    Session { id: session }

    MeshView {   // the base
        session: session
        csgRole: MeshView.Base; instanceId: 1
        shape: MeshView.Sphere; size: Qt.vector3d(80, 80, 80)
        color: "#e8dcc0"; opacity: opacitySlider.value
        surfaceMode: root.modes[modeCombo.currentIndex].mode
    }
    MeshView {   // cuts a pocket, cut faces in the tool's colour
        session: session
        csgRole: MeshView.Subtract; targetId: 1; colorCutFaces: true
        shape: MeshView.Box; size: Qt.vector3d(30, 30, 30)
        color: "#3a9d5d"; position: Qt.vector3d(cutX.value, 0, 30)
    }
    MeshView {   // paints what it contains and shows its interior
        session: session
        csgRole: MeshView.Paint; targetId: 1; paintInside: true
        shape: MeshView.Box; size: Qt.vector3d(30, 30, 30)
        color: "#d04040"; position: Qt.vector3d(-20, paintY.value, -10)
    }
    Component.onCompleted: session.orbit.frame(Qt.vector3d(0, 0, 0), 55)

    SceneWindow {
        id: view
        anchors.fill: parent
        session: session
        CSGVisualizer { maxLayers: 6; fragmentsPerPixel: 16 }
    }

    Pane {
        anchors { left: parent.left; top: parent.top; margins: 12 }
        opacity: 0.9
        ColumnLayout {
            ComboBox { id: modeCombo; model: root.modes; textRole: "text"; Layout.fillWidth: true }
            Label { text: "Base opacity" }
            Slider { id: opacitySlider; from: 0.2; to: 1; value: 0.6 }
            Label { text: "Subtract tool x" }
            Slider { id: cutX; from: -40; to: 40; value: 0 }
            Label { text: "Paint tool y" }
            Slider { id: paintY; from: -40; to: 40; value: 0 }
            Label { text: view.sceneError; color: "tomato"; visible: text !== "" }
        }
    }
}
