import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import MVX.QtQuick 1.0
import ABufferViewer 1.0

Window {
    id: root
    width: 1280; height: 800; visible: true
    title: "MVX A-buffer transparency"
    color: "black"

    // (the Session id differs from the property name: inside a delegate `session: session` would bind to itself)
    Session { id: scene }
    ABufferController { id: controller; session: scene }

    readonly property int maxShells: 16
    readonly property vector3d shellCentre: Qt.vector3d(-70, 0, 0)
    readonly property vector3d platesCentre: Qt.vector3d(70, 0, 0)

    // --- exhibit 1: concentric translucent shells (one shared centre) pierced by an opaque rod ---------------------
    Instantiator {
        model: root.maxShells
        delegate: MeshView {
            required property int index
            session: scene
            shape: MeshView.Sphere
            size: Qt.vector3d(16 + 6.8 * index, 0, 0)
            color: Qt.hsva(index / root.maxShells, 0.8, 1.0, 1.0)
            opacity: opacitySlider.value
            visible: index < shellSlider.value
            position: root.shellCentre
        }
    }
    MeshView {
        session: scene
        shape: MeshView.Cylinder; size: Qt.vector3d(6, 6, 150)
        color: "#e6e6eb"; position: root.shellCentre
    }

    // --- exhibit 2: three translucent plates cutting through each other ---------------------------------------------
    MeshView {
        session: scene
        shape: MeshView.Box; size: Qt.vector3d(90, 90, 2)
        color: "#f24d40"; opacity: Math.min(1, opacitySlider.value * 1.8); position: root.platesCentre
    }
    MeshView {
        session: scene
        shape: MeshView.Box; size: Qt.vector3d(90, 2, 90)
        color: "#4de659"; opacity: Math.min(1, opacitySlider.value * 1.8); position: root.platesCentre
    }
    MeshView {
        session: scene
        shape: MeshView.Box; size: Qt.vector3d(2, 90, 90)
        color: "#4d80ff"; opacity: Math.min(1, opacitySlider.value * 1.8); position: root.platesCentre
    }
    Component.onCompleted: scene.orbit.frame(Qt.vector3d(0, 0, 0), 110)

    SceneWindow {
        id: view
        anchors.fill: parent
        session: scene
    }

    Pane {
        anchors { left: parent.left; top: parent.top; margins: 12 }
        opacity: 0.92
        width: 320
        ColumnLayout {
            anchors.fill: parent
            Label { text: "Transparency"; font.bold: true }
            ComboBox {
                Layout.fillWidth: true
                model: controller.modeNames
                currentIndex: controller.mode
                onActivated: controller.mode = currentIndex
            }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 12
                text: [
                    "Sorted orders whole objects by their centres: the shells share one centre, so their order is arbitrary, and the crossing plates are wrong on one side of every intersection.",
                    "Weighted blended needs no order, but it only approximates: the shells' colours blend into a muddy average.",
                    "Depth peeling is exact for its first 4 layers per pixel; the inner shells are lost.",
                    "The A-buffer stores every translucent fragment of a pixel in a linked list and sorts it at the end: exact for any number of shells, crossings included."
                ][controller.mode]
            }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 12; color: "tomato"
                visible: view.framesRendered > 0 && view.effectiveTransparency !== controller.mode
                text: "Unavailable with " + controller.sampleCount + "x MSAA: drawing "
                      + controller.modeNames[view.effectiveTransparency]
            }

            Label { text: "Pool"; font.bold: true }
            RowLayout {
                enabled: controller.mode === 3
                Label { text: "Nodes / pixel" }
                Slider {
                    Layout.fillWidth: true
                    from: 1; to: 48; stepSize: 1; value: controller.nodesPerPixel
                    onMoved: controller.nodesPerPixel = value
                }
                Label { text: controller.nodesPerPixel }
            }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 12
                readonly property real pixels: Math.max(1, view.width * view.height * Screen.devicePixelRatio * Screen.devicePixelRatio)
                text: view.aBufferCapacity === 0 ? "(the A-buffer is not in use)"
                    : "fragments: " + view.aBufferFragments + " of " + view.aBufferCapacity
                      + " (" + (100 * view.aBufferFragments / view.aBufferCapacity).toFixed(0) + "%)"
                      + "\naverage depth complexity: " + (view.aBufferFragments / pixels).toFixed(2) + " per pixel"
                      + "\nGPU memory: " + (view.aBufferBytes / 1048576).toFixed(1) + " MiB, "
                      + controller.sampleCount + " sample(s)"
            }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap; font.pixelSize: 12
                visible: view.aBufferCapacity > 0
                color: view.aBufferDroppedFragments > 0 || view.aBufferTruncatedPixels > 0 ? "tomato" : "#66e680"
                text: view.aBufferDroppedFragments > 0 || view.aBufferTruncatedPixels > 0
                      ? "overflow: " + view.aBufferDroppedFragments + " fragments dropped, "
                        + view.aBufferTruncatedPixels + " pixels truncated"
                      : "everything fits"
            }

            Label { text: "Scene"; font.bold: true }
            RowLayout {
                Label { text: "Shells" }
                Slider { id: shellSlider; Layout.fillWidth: true; from: 1; to: root.maxShells; stepSize: 1; value: 10 }
                Label { text: shellSlider.value }
            }
            Label { text: "Opacity" }
            Slider { id: opacitySlider; Layout.fillWidth: true; from: 0.05; to: 0.6; value: 0.25 }
            Button { text: "Frame"; onClicked: scene.orbit.frame(Qt.vector3d(0, 0, 0), 110) }
            Label { text: view.error || view.sceneError; color: "tomato"; visible: text !== ""; wrapMode: Text.Wrap; Layout.fillWidth: true }
        }
    }
}
