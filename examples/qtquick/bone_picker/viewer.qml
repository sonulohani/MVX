import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import QtQml
import MVX.QtQuick 1.0
import BonePicker 1.0

Window {
    id: root
    width: 1100; height: 720; visible: true
    title: "MVX bone point picking"
    color: "black"

    Session { id: scene }

    MeshView {
        id: bone
        session: scene
        color: "#e8dcc0"
        source: boneFiles.length > 0 ? boneFiles[boneCombo.currentIndex].url : ""
        normalMode: MeshView.Vertex
    }

    BonePicker { id: picker }

    // (the Session id differs from the property name: inside a delegate `session: session` would bind to itself)
    // one small sphere per picked point; the last one is highlighted
    Instantiator {
        model: picker.points
        delegate: MeshView {
            required property int index
            required property var modelData
            session: scene
            shape: MeshView.Sphere
            size: Qt.vector3d(1, 1, 1).times(Math.max(bone.boundsRadius * 0.03, 1))
            position: modelData
            color: index === picker.points.length - 1 ? "#ff5040" : "#40a0ff"
        }
    }

    function frameBone() {
        picker.clear()
        scene.orbit.frame(bone.boundsCenter, Math.max(bone.boundsRadius, 1))
    }
    Component.onCompleted: frameBone()

    SceneWindow {
        id: view
        anchors.fill: parent
        session: scene
        // Picking runs on the GPU: pick() queues it, `picked` delivers the surface point a frame later.
        onClicked: (x, y, button) => {
            if (button === Qt.LeftButton)
                pick(x, y)
            else if (button === Qt.RightButton)
                picker.undo()
        }
        onPicked: (requestId, hit, point, entityId) => {
            if (hit && entityId === bone.entityId) // ignore the markers themselves
                picker.add(point)
        }
    }

    Pane {
        anchors { left: parent.left; top: parent.top; margins: 12 }
        opacity: 0.92
        ColumnLayout {
            spacing: 8
            ComboBox {
                id: boneCombo
                Layout.preferredWidth: 300
                model: boneFiles
                textRole: "name"
                enabled: boneFiles.length > 0
                onActivated: Qt.callLater(root.frameBone) // after the new source is bound
            }
            Label { text: picker.summary; Layout.preferredWidth: 300; wrapMode: Text.Wrap }
            RowLayout {
                Button { text: "Undo"; enabled: picker.points.length > 0; onClicked: picker.undo() }
                Button { text: "Clear"; enabled: picker.points.length > 0; onClicked: picker.clear() }
            }
            Label { visible: bone.error !== ""; text: bone.error; color: "tomato"; wrapMode: Text.Wrap; Layout.preferredWidth: 300 }
            Label { visible: boneFiles.length === 0; text: "No .stl files found"; color: "tomato" }
        }
    }

    Text {
        anchors { left: parent.left; bottom: parent.bottom; margins: 8 }
        color: "white"
        text: "click: place point   right-click: undo   drag: orbit   right-drag: pan   wheel: zoom"
    }
}
