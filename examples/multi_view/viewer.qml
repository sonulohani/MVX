import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import MVX.QtQuick 1.0

Window {
    width: 1400; height: 700; visible: true
    title: "MVX multi-view"
    color: "black"

    // One independent view: its own Session (scene + camera), one MeshView and
    // a combo box choosing the mesh.
    component MeshPane: Item {
        id: pane
        property int initialIndex: 0

        Session { id: session }

        MeshView {
            id: mesh
            session: session
            color: "#e8dcc0"
            source: meshFiles.length > 0 ? meshFiles[combo.currentIndex].url : ""
        }

        function frameMesh() {
            session.orbit.frame(mesh.boundsCenter, Math.max(mesh.boundsRadius, 1))
        }
        Component.onCompleted: frameMesh()

        SceneWindow {
            anchors.fill: parent
            session: session
        }

        ComboBox {
            id: combo
            anchors { left: parent.left; top: parent.top; margins: 12 }
            width: 280
            model: meshFiles
            textRole: "name"
            currentIndex: Math.min(pane.initialIndex, Math.max(meshFiles.length - 1, 0))
            enabled: meshFiles.length > 0
            onActivated: Qt.callLater(pane.frameMesh) // after the new source is bound
        }

        Label {
            anchors { left: parent.left; bottom: parent.bottom; margins: 8 }
            visible: mesh.error !== "" || meshFiles.length === 0
            color: "tomato"
            text: meshFiles.length === 0 ? "No .stl files found" : mesh.error
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 2
        MeshPane { Layout.fillWidth: true; Layout.fillHeight: true; initialIndex: 0 }
        MeshPane { Layout.fillWidth: true; Layout.fillHeight: true; initialIndex: 3 }
    }

    Text {
        anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; margins: 8 }
        color: "white"; text: "drag: orbit   right-drag: pan   wheel: zoom (per view)"
    }
}
