import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import MVX.QtQuick 1.0
import TransparencyViewer 1.0

Window {
    id: root
    width: 1280; height: 800; visible: true
    title: "MVX unified transparency"
    color: "black"

    Session { id: session }
    SceneController { id: controller; session: session }

    // --- meshes inside and around the volume (a 128 mm cube centred on the origin) -----------------------
    MeshView {   // opaque: volume rays end here, also from inside the volume
        session: session
        shape: MeshView.Cylinder; size: Qt.vector3d(14, 14, 70)
        color: "#f27319"; position: Qt.vector3d(0, -22, 0)
    }
    MeshView {
        session: session
        shape: MeshView.Sphere; size: Qt.vector3d(52, 52, 52)
        color: "#4080ff"; opacity: meshOpacity.value; position: Qt.vector3d(28, 10, 14)
    }
    MeshView {
        session: session
        shape: MeshView.Box; size: Qt.vector3d(38, 38, 38)
        color: "#40d966"; opacity: meshOpacity.value; position: Qt.vector3d(-28, -6, -10)
    }
    MeshView {
        session: session
        shape: MeshView.Box; size: Qt.vector3d(90, 8, 60)
        color: "#b359e6"; opacity: meshOpacity.value * 0.75; position: Qt.vector3d(0, 24, 6)
    }
    MeshView {   // marks the last pick
        id: marker
        session: session
        shape: MeshView.Sphere; size: Qt.vector3d(4, 4, 4)
        color: "white"; position: Qt.vector3d(0, 0, -1000)
    }

    // --- CSG: a translucent sphere above the volume, cut by one box and painted by another ---------------
    readonly property vector3d csgCentre: Qt.vector3d(0, 0, 90)
    MeshView {
        id: csgBase
        session: session
        csgRole: MeshView.Base; instanceId: 1
        shape: MeshView.Sphere; size: Qt.vector3d(48, 48, 48)
        color: "#e6dbbf"; opacity: csgOpacity.value; position: root.csgCentre
    }
    MeshView {
        id: csgCut
        session: session
        csgRole: MeshView.Subtract; targetId: 1; colorCutFaces: true
        shape: MeshView.Box; size: Qt.vector3d(22, 22, 22)
        color: "#40a666"; position: root.csgCentre.plus(Qt.vector3d(cutX.value, 0, 22))
    }
    MeshView {
        id: csgPaint
        session: session
        csgRole: MeshView.Paint; targetId: 1; paintInside: true
        shape: MeshView.Box; size: Qt.vector3d(22, 22, 22)
        color: "#d94040"; position: root.csgCentre.plus(Qt.vector3d(-14, paintY.value, -6))
    }
    Component.onCompleted: session.orbit.frame(Qt.vector3d(0, 0, 40), 110)

    // --- picking: results arrive a frame later -----------------------------------------------------------
    property string pickText: "Click the scene to pick."
    property string pickSurface: ""
    property vector3d pickNormal: Qt.vector3d(0, 0, 0)
    property bool pickHasNormal: false
    property int pickKind: 0
    property int pickTool: -1
    function entityName(id) {
        if (id === csgBase.entityId) return "CSG base"
        if (id === csgCut.entityId) return "CSG cut tool"
        if (id === csgPaint.entityId) return "CSG paint tool"
        return "mesh #" + id
    }
    function fmt(v) { return v.x.toFixed(1) + ", " + v.y.toFixed(1) + ", " + v.z.toFixed(1) }

    SceneWindow {
        id: view
        anchors.fill: parent
        session: session
        CSGVisualizer { maxLayers: 6; fragmentsPerPixel: 16 }
        onClicked: (x, y, button) => { if (button === Qt.LeftButton) pick(x, y) }
        onPickedSurface: (requestId, surface, toolId, normal, hasNormal) => {
            root.pickKind = surface
            root.pickTool = toolId
            root.pickNormal = normal
            root.pickHasNormal = hasNormal
        }
        onPicked: (requestId, hit, point, entityId) => {
            if (!hit || entityId === marker.entityId) {
                root.pickText = "nothing under the cursor"
                return
            }
            marker.position = point
            const kinds = ["mesh", "CSG base surface", "CSG cut face", "CSG paint interior"]
            let t = "surface: " + kinds[root.pickKind] + "\nentity: " + root.entityName(entityId)
            if (root.pickKind > 0 && (root.pickTool === csgCut.entityId || root.pickTool === csgPaint.entityId))
                t += "\ntool: " + root.entityName(root.pickTool)
            t += "\npoint: " + root.fmt(point)
            if (root.pickHasNormal)
                t += "\nnormal: " + root.fmt(root.pickNormal)
            root.pickText = t
        }
    }

    Pane {
        anchors { left: parent.left; top: parent.top; margins: 12 }
        opacity: 0.92
        width: 300
        ColumnLayout {
            anchors.fill: parent
            Label { text: "Transparency"; font.bold: true }
            ComboBox {
                Layout.fillWidth: true
                model: controller.modeNames
                currentIndex: controller.mode
                onActivated: controller.mode = currentIndex
            }
            RowLayout {
                enabled: controller.mode === 2
                Label { text: "Peel layers" }
                Slider {
                    Layout.fillWidth: true
                    from: 1; to: 8; stepSize: 1; value: controller.peelLayers
                    onMoved: controller.peelLayers = value
                }
                Label { text: controller.peelLayers }
            }
            RowLayout {
                enabled: controller.mode === 3
                Label { text: "Nodes / pixel" }
                Slider {
                    Layout.fillWidth: true
                    from: 1; to: 32; stepSize: 1; value: controller.aBufferNodes
                    onMoved: controller.aBufferNodes = value
                }
                Label { text: controller.aBufferNodes }
            }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 12
                text: controller.mode === 0 ? "Sorted: each volume or CSG result is one object in the back-to-front order."
                    : controller.mode === 1 ? "Weighted blended: order independent, an approximation."
                    : controller.mode === 2 ? "Depth peeling: exact per pixel for the first layers; the volume is composited between the peeled mesh layers."
                    : "A-buffer: every translucent fragment is stored in a per-pixel list and sorted; the volume is cut at the meshes inside it. No layer limit."
            }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 12
                visible: controller.mode === 3 && view.aBufferCapacity > 0
                text: view.aBufferFragments + " / " + view.aBufferCapacity + " fragments ("
                      + (view.aBufferBytes / 1048576).toFixed(0) + " MiB)"
                      + (view.aBufferDroppedFragments > 0 || view.aBufferTruncatedPixels > 0
                         ? "\noverflow: " + view.aBufferDroppedFragments + " dropped, " + view.aBufferTruncatedPixels + " pixels truncated" : "")
            }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 12; color: "tomato"
                visible: view.framesRendered > 0 && view.effectiveTransparency !== controller.mode
                text: "Unavailable here; drawing " + controller.modeNames[view.effectiveTransparency]
            }
            Label { text: "Scene"; font.bold: true }
            CheckBox { text: "Volume"; checked: controller.volumeVisible; onToggled: controller.volumeVisible = checked }
            Label { text: "Volume opacity" }
            Slider { Layout.fillWidth: true; from: 0; to: 3; value: controller.volumeOpacity; onMoved: controller.volumeOpacity = value }
            Label { text: "Translucent meshes" }
            Slider { id: meshOpacity; Layout.fillWidth: true; from: 0.05; to: 1; value: 0.4 }
            Label { text: "CSG base opacity" }
            Slider { id: csgOpacity; Layout.fillWidth: true; from: 0.1; to: 1; value: 0.55 }
            Label { text: "CSG cut tool x" }
            Slider { id: cutX; Layout.fillWidth: true; from: -20; to: 20; value: 4 }
            Label { text: "CSG paint tool y" }
            Slider { id: paintY; Layout.fillWidth: true; from: -20; to: 20; value: 0 }
            Button { text: "Frame"; onClicked: session.orbit.frame(Qt.vector3d(0, 0, 40), 110) }
            Label { text: "Pick"; font.bold: true }
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: root.pickText }
            Label { text: view.error || view.sceneError; color: "tomato"; visible: text !== ""; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }
}
