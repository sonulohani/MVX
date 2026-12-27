import QtQuick
import QtQuick.Controls
import QtQuick.Window
import MVX.QtQuick 1.0

Window {
    id: root
    width: 1100; height: 700; visible: true
    title: "MVX picking"
    color: "black"

    property string hoverText: "move the mouse over an object"
    property string clickText: ""
    property var landmarks: []
    property var landmarkLabels: []

    Session { id: session }

    MeshView { id: ball; session: session; shape: MeshView.Sphere; size: Qt.vector3d(60, 60, 60)
        position: Qt.vector3d(-60, 0, 0); color: "#e8dcc0" }
    MeshView { id: block; session: session; shape: MeshView.Box; size: Qt.vector3d(50, 50, 50)
        position: Qt.vector3d(50, 0, 0); color: "#9fb0d0"; csgRole: MeshView.CsgBase; instanceId: 1 }
    MeshView { id: drill; session: session; shape: MeshView.Sphere; size: Qt.vector3d(36, 36, 36)
        position: Qt.vector3d(50, -28, 0); color: "#e06050"; csgRole: MeshView.CsgSubtract; targetId: 1
        colorCutFaces: true }

    // visualisation of the hovered surface normal and the placed landmarks
    LineView { id: normalLine; session: session; visible: false; color: "yellow"; widthPixels: 3; showEndpoints: true }
    PointView { session: session; points: root.landmarks; labels: root.landmarkLabels; color: "#40c0ff"; sizePixels: 10 }

    function name(entityId) {
        return entityId === ball.entityId ? "ball" : entityId === block.entityId ? "block"
             : entityId === drill.entityId ? "drill" : "entity " + entityId
    }
    function vec(v) { return v.x.toFixed(1) + " " + v.y.toFixed(1) + " " + v.z.toFixed(1) }
    function describe(hit) {
        const surfaces = ["mesh", "CSG surface", "CSG cut face", "CSG paint interior", "volume", "slice",
                          "annotation", "custom"]
        let s = name(hit.entityId) + " (" + surfaces[hit.surface] + ")\nworld " + vec(hit.position)
        if (hit.hasNormal)
            s += "\nnormal " + vec(hit.normal)
        if (hit.primitiveId !== undefined)
            s += "\ntriangle " + hit.primitiveId + ", vertex " + hit.vertexId + "\nbarycentric " + vec(hit.barycentric)
        if (hit.surfaceClass !== undefined && hit.toolId !== 0 && hit.surface !== 0)
            s += "\ntool " + name(hit.toolId)
        return s
    }

    SceneWindow {
        id: view
        anchors.fill: parent
        session: session
        hoverPicking: true
        // the normal line and the landmarks must not hide what they annotate
        pickTargets: SceneWindow.PickMeshes | SceneWindow.PickCsg

        property int listRequest: -1

        onHovered: (requestId, hits) => {
            normalLine.visible = hits.length > 0 && hits[0].hasNormal
            if (hits.length === 0) {
                root.hoverText = "nothing"
                return
            }
            const hit = hits[0]
            root.hoverText = root.describe(hit)
            normalLine.start = hit.position
            normalLine.end = hit.position.plus(hit.normal.times(15))
        }
        onClicked: (x, y, button) => {
            if (button === Qt.LeftButton)
                pick(x, y)
            else
                listRequest = pickDetailed(x, y, 8, SceneWindow.PickEverything)
        }
        onPicked: (requestId, hit, point, entityId) => {
            if (!hit)
                return
            root.landmarks = root.landmarks.concat([point])
            root.landmarkLabels = root.landmarkLabels.concat([String(root.landmarks.length)])
        }
        onPickFinished: (requestId, hits) => {
            if (requestId === listRequest)
                root.clickText = hits.length === 0 ? "nothing there"
                    : hits.map(h => root.name(h.entityId) + " at " + h.distance.toFixed(1)).join("\n")
        }
    }

    Component.onCompleted: session.orbit.frame(Qt.vector3d(0, 0, 0), 100)

    Pane {
        anchors { left: parent.left; top: parent.top; margins: 12 }
        opacity: 0.92
        Column {
            spacing: 8
            Label { text: root.hoverText; font.family: "monospace" }
            Label { text: root.clickText; visible: text !== "" }
            Button {
                text: "Clear landmarks"
                onClicked: { root.landmarks = []; root.landmarkLabels = [] }
            }
        }
    }

    Text {
        anchors { left: parent.left; bottom: parent.bottom; margins: 8 }
        color: "white"
        text: "hover: pick   click: landmark   right-click: list all   drag: orbit   wheel: zoom"
    }
}
