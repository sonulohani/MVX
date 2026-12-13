import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import MVX.QtQuick 1.0

Window {
    id: root
    width: 1400; height: 700; visible: true
    title: "MVX shared GPU resources"
    color: "black"

    property int viewCount: 2
    function megabytes(bytes) { return (bytes / (1024 * 1024)).toFixed(2) + " MB" }

    // One session: the scene, the camera and the mesh library all views share.
    Session { id: scene }
    MeshView {
        id: mesh
        session: scene
        color: "#e8dcc0"
        source: meshFiles.length > 0 ? meshFiles[combo.currentIndex].url : ""
    }
    function frameMesh() { scene.orbit.frame(mesh.boundsCenter, Math.max(mesh.boundsRadius, 1)) }
    Component.onCompleted: frameMesh()

    // Each SceneWindow builds its own Engine over Qt's Vulkan device. The first one reports the counters
    // (they cover every view on the device).
    RowLayout {
        anchors.fill: parent
        spacing: 2
        Repeater {
            id: views
            model: root.viewCount
            SceneWindow {
                Layout.fillWidth: true; Layout.fillHeight: true
                session: scene   // (a Session id named `session` would bind to this item's own property)
            }
            onItemAdded: (index, item) => { if (index === 0) root.first = item }
        }
    }

    property var first: null   // the first view reports the counters

    Pane {
        anchors { left: parent.left; top: parent.top; margins: 12 }
        opacity: 0.92
        width: 300
        ColumnLayout {
            anchors.fill: parent
            ComboBox {
                id: combo
                Layout.fillWidth: true
                model: meshFiles; textRole: "name"
                enabled: meshFiles.length > 0
                onActivated: Qt.callLater(root.frameMesh)
            }
            RowLayout {
                Button { text: "Add view"; enabled: root.viewCount < 6; onClicked: root.viewCount++ }
                Button { text: "Remove view"; enabled: root.viewCount > 1; onClicked: root.viewCount-- }
            }
            Label { text: "Shared GPU state"; font.bold: true }
            Label { text: "views on the device: " + (root.first ? root.first.gpuDeviceViews : 0) }
            Label { text: "GPU bytes tracked: " + root.megabytes(root.first ? root.first.gpuMemoryBytes : 0) }
            Label { text: "mesh uploads: " + (root.first ? root.first.gpuMeshUploads : 0) }
            Label { text: "mesh bytes resident: " + root.megabytes(root.first ? root.first.gpuMeshBytes : 0) }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 12
                text: "Every view has its own Engine, but they share Qt's Vulkan device and the mesh cache. Add views: the mesh is still uploaded once. Switch the mesh: one more upload, however many views show it."
            }
            Label { text: root.first ? (root.first.error || root.first.sceneError) : ""; color: "tomato"; visible: text !== ""; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }
}
