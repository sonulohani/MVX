import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import MVX.QtQuick 1.0

Window {
    id: root
    width: 1100; height: 700; visible: true
    title: "MVX mesh viewer"
    color: "black"

    readonly property var normalModes: [
        { text: "Vertex normals (smooth)", mode: MeshView.Vertex },
        { text: "Face normals (flat)", mode: MeshView.Face },
        { text: "Face-vertex normals (crease angle)", mode: MeshView.FaceVertex }
    ]

    Session { id: session }

    MeshView {
        id: mesh
        session: session
        color: "#e8dcc0"
        source: meshFiles.length > 0 ? meshFiles[meshCombo.currentIndex].url : ""
        normalMode: root.normalModes[normalsCombo.currentIndex].mode
        creaseAngle: creaseSlider.value
    }

    function frameMesh() {
        session.orbit.frame(mesh.boundsCenter, Math.max(mesh.boundsRadius, 1))
    }
    Component.onCompleted: frameMesh()

    SceneWindow {
        anchors.fill: parent
        session: session
    }

    Pane {
        anchors { left: parent.left; top: parent.top; margins: 12 }
        opacity: 0.92
        ColumnLayout {
            spacing: 8
            Label { text: "Mesh" }
            ComboBox {
                id: meshCombo
                Layout.preferredWidth: 280
                model: meshFiles
                textRole: "name"
                enabled: meshFiles.length > 0
                onActivated: Qt.callLater(root.frameMesh) // after the new source is bound
            }
            Label { text: "Normals" }
            ComboBox {
                id: normalsCombo
                Layout.preferredWidth: 280
                model: root.normalModes
                textRole: "text"
            }
            Label {
                visible: normalsCombo.currentIndex === 2
                text: "Crease angle: " + Math.round(creaseSlider.value) + "°"
            }
            Slider {
                id: creaseSlider
                visible: normalsCombo.currentIndex === 2
                Layout.fillWidth: true
                from: 1; to: 90; value: 40
            }
            Label {
                visible: mesh.error !== ""
                text: mesh.error
                color: "tomato"
                wrapMode: Text.Wrap
                Layout.preferredWidth: 280
            }
            Label {
                visible: meshFiles.length === 0
                text: "No .stl files found"
                color: "tomato"
            }
        }
    }

    Text {
        anchors { left: parent.left; bottom: parent.bottom; margins: 8 }
        color: "white"; text: "drag: orbit   right-drag: pan   wheel: zoom"
    }
}
