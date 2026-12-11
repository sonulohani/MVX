import QtQuick
import QtQuick.Window
import MVX.QtQuick 1.0

Window {
    width: 960; height: 600; visible: true
    title: "MVX Qt Quick viewer"
    color: "black"

    Session { id: session }

    MeshView { session: session; shape: MeshView.Cylinder; size: Qt.vector3d(30, 30, 160)
               position: Qt.vector3d(0, 0, -80); color: "#e8dcc0" }
    MeshView { session: session; shape: MeshView.Sphere; size: Qt.vector3d(50, 50, 50)
               position: Qt.vector3d(0, 0, 90); color: "#4aa3ff"; opacity: 0.5 }

    SceneWindow {
        anchors.fill: parent
        session: session
        Component.onCompleted: session.orbit.frame(Qt.vector3d(0, 0, 0), 120)
    }

    Text {
        anchors { left: parent.left; bottom: parent.bottom; margins: 8 }
        color: "white"; text: "drag: orbit   right-drag: pan   wheel: zoom"
    }
}
