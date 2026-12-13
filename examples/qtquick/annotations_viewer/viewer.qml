import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import MVX.QtQuick 1.0

Window {
    id: root
    width: 1500; height: 900; visible: true
    title: "MVX annotation primitives - surgical planning screen"
    color: "#101418"

    property int tool: 0                      // 0 navigate / gizmo, 1 landmark, 2 measure
    property var userLandmarks: []
    property var userLabels: []
    property var pendingPoint: null
    property int measureCount: 0
    property int probeSeed: 1
    property real resectionDepth: 9
    property real varus: 0

    Session { id: scene }

    // ---- the bones --------------------------------------------------------------------------------
    MeshView { id: femur; session: scene; source: knee.femurUrl; color: "#ede3cc"; visible: !heatCheck.checked; opacity: boneOpacity.value }
    MeshView { id: tibia; session: scene; source: knee.tibiaUrl; color: "#ede3cc"; opacity: boneOpacity.value }
    MeshView { id: hip; session: scene; source: knee.hipUrl; color: "#ede3cc"; opacity: boneOpacity.value }

    // ---- primitives -------------------------------------------------------------------------------
    PointView {   // CT landmarks
        session: scene; visible: chkLandmarks.checked
        style: PointView.Target; sizePixels: 11
        points: [knee.femoralHead, knee.kneeCenter, knee.medialEpicondyle, knee.lateralEpicondyle, knee.plateauCenter, knee.ankleCenter]
        labels: ["Femoral head", "Knee centre", "", "", "Plateau", "Ankle"]
    }
    LineView {    // mechanical axes
        session: scene; visible: chkAxes.checked
        start: knee.femoralHead; end: knee.kneeCenter
        extendStartMm: 45; extendEndMm: 25; color: "#ffd926"; dashPixels: dash.value
        label: "Femoral mechanical axis"
    }
    LineView {
        session: scene; visible: chkAxes.checked
        start: knee.plateauCenter; end: knee.ankleCenter
        extendStartMm: 25; extendEndMm: 40; color: "#33d9f2"; dashPixels: dash.value
        label: "Tibial mechanical axis"
    }
    PolylineView {   // drill trajectory
        session: scene; visible: chkTrajectory.checked
        points: knee.trajectory; color: "#ff8c26"; widthPixels: 3; showVertices: true; showDirection: true
    }
    PlaneView {      // distal resection plane
        session: scene; visible: chkPlane.checked
        center: knee.resection(root.resectionDepth, root.varus).center
        normal: knee.resection(root.resectionDepth, root.varus).normal
        width: 90; height: 80; gridLines: 3
    }
    TextView {
        session: scene; visible: chkPlane.checked
        text: "Distal resection " + root.resectionDepth.toFixed(1) + " mm\nVarus " + root.varus.toFixed(1) + "°"
        position: knee.resection(root.resectionDepth, root.varus).center.plus(Qt.vector3d(-62, 0, 34))
        hAlign: TextView.Right; vAlign: TextView.Middle; background: "#b30d1a33"
    }
    ArrowView {
        session: scene; visible: chkArrow.checked
        start: knee.kneeCenter.plus(Qt.vector3d(-10, -35, -40))
        end: knee.kneeCenter.plus(Qt.vector3d(30, -35, -40))
        color: "#4dd959"; label: "Medial shift 2.0 mm"
    }
    TextView {       // 3D label + HUD
        session: scene; visible: chkText.checked
        text: "Tibial entry"; position: knee.tibialEntry; color: "#ffcc80"; offsetX: 10; offsetY: 14; background: "#80000000"
    }
    TextView {
        session: scene; visible: chkText.checked
        text: "MVX annotation primitives (Qt Quick)\nRight knee: total knee planning (demo data)"
        screenSpace: true; corner: TextView.TopLeft; background: "#73000000"; color: "#d9ebff"
    }
    TextView {
        session: scene; visible: chkText.checked
        text: "HKA " + hka.value.toFixed(1) + "°   probe points " + probe.count + "\nTool: " + ["navigate", "landmark", "measure"][root.tool]
        screenSpace: true; corner: TextView.TopRight; background: "#73000000"
    }
    PointCloudView { id: probe; session: scene; visible: chkProbe.checked; palette: PointCloudView.Turbo; sizePixels: 5 }
    ScalarFieldView {
        id: heat
        session: scene; visible: heatCheck.checked
        palette: heatPalette.currentIndex; rangeMin: heatPalette.currentIndex === 3 ? -heatRange.value : 0; rangeMax: heatRange.value
        legendTitle: "Registration error"
    }
    MeshView {       // implant proxy
        id: implant
        session: scene; visible: chkImplant.checked
        shape: MeshView.Box; size: Qt.vector3d(62, 56, 28); color: "#33bfb3"; opacity: 0.5
        position: knee.kneeCenter.plus(Qt.vector3d(0, 0, -22))
    }
    TransformGizmo {
        id: gizmo
        session: scene; target: implant; visible: chkImplant.checked
        mode: gizmoMode.currentIndex; localSpace: localCheck.checked; snap: snapCheck.checked
    }
    OrientationMarker { session: scene; visible: chkMarker.checked }
    MeasurementView {
        id: hka
        session: scene; visible: chkMeasures.checked
        type: MeasurementView.Angle; prefix: "HKA "; color: "#ffe633"
        points: [knee.femoralHead, knee.kneeCenter, knee.ankleCenter]
    }
    MeasurementView {
        session: scene; visible: chkMeasures.checked
        prefix: "Femur "; color: "#e699ff"
        points: [knee.femoralHead.plus(Qt.vector3d(-45, 0, 0)), knee.kneeCenter.plus(Qt.vector3d(-45, 0, 0))]
    }
    MeasurementView {
        session: scene; visible: chkMeasures.checked
        prefix: "TEA "; color: "#80ffb3"
        points: [knee.medialEpicondyle, knee.lateralEpicondyle]
    }
    CrosshairView {
        session: scene; visible: chkCrosshair.checked
        position: Qt.vector3d(knee.kneeCenter.x + cx.value, knee.kneeCenter.y + cy.value, knee.kneeCenter.z + cz.value)
        useBounds: true; showPlanes: true
        boundsMin: knee.kneeCenter.plus(Qt.vector3d(-90, -90, -70)); boundsMax: knee.kneeCenter.plus(Qt.vector3d(90, 90, 120))
    }
    // user landmarks and measurements
    PointView {
        session: scene; points: root.userLandmarks; labels: root.userLabels
        color: "#ffe61a"; style: PointView.Cross; sizePixels: 14
    }
    Instantiator {
        id: userMeasures
        model: ListModel {}
        delegate: MeasurementView {
            required property var a
            required property var b
            required property string name
            session: scene; prefix: name + " "; color: "#ff8cd9"; points: [a, b]
        }
    }

    function frameKnee() { scene.orbit.frame(knee.focus, 120) }
    function frameLeg() { scene.orbit.frame(knee.legCenter, knee.legRadius) }
    function clearUser() {
        userLandmarks = []; userLabels = []; pendingPoint = null; userMeasures.model.clear(); measureCount = 0
        probe.clear()
    }
    function digitize(n) {
        const pts = knee.probeSamples(n, probeSeed++)
        for (let i = 0; i < pts.length; ++i) probe.addPoint(pts[i], pts[i].z)
    }
    Component.onCompleted: {
        frameKnee()
        scene.orbit.azimuth = -35
        scene.orbit.elevation = 14
        digitize(120)
        knee.buildHeatMap(heat)
    }

    SceneWindow {
        id: view
        anchors { left: panel.right; top: parent.top; bottom: parent.bottom; right: parent.right }
        session: scene
        interactive: false          // the overlay below drives the orbit so the gizmo can take drags

        onPicked: (requestId, hit, point, entityId) => {
            if (!hit) return
            if (root.tool === 1) {
                root.userLandmarks = root.userLandmarks.concat([point])
                root.userLabels = root.userLabels.concat(["P" + root.userLandmarks.length])
            } else if (root.tool === 2) {
                if (root.pendingPoint === null) root.pendingPoint = point
                else {
                    root.measureCount++
                    userMeasures.model.append({ a: root.pendingPoint, b: point, name: "D" + root.measureCount })
                    root.pendingPoint = null
                }
            }
        }

        MouseArea {
            id: pointer
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            property real lastX: 0
            property real lastY: 0
            property real pressX: 0
            property real pressY: 0
            property bool moved: false
            property bool gizmoDrag: false
            onPressed: (m) => {
                lastX = pressX = m.x; lastY = pressY = m.y; moved = false
                gizmoDrag = m.button === Qt.LeftButton && gizmo.press(view, m.x, m.y)
            }
            onPositionChanged: (m) => {
                if (gizmoDrag) { gizmo.move(view, m.x, m.y); return }
                if (!pressed) { gizmo.hover(view, m.x, m.y); return }
                if (Math.abs(m.x - pressX) + Math.abs(m.y - pressY) > 4) moved = true
                if (m.buttons & Qt.LeftButton) scene.orbit.orbitBy(m.x - lastX, m.y - lastY)
                else if (m.buttons & Qt.RightButton) scene.orbit.panBy(m.x - lastX, m.y - lastY, Math.max(height, 1))
                lastX = m.x; lastY = m.y
            }
            onReleased: (m) => {
                if (gizmoDrag) { gizmo.release(); gizmoDrag = false; return }
                if (!moved && m.button === Qt.LeftButton && root.tool !== 0) view.pick(m.x, m.y)
            }
            onWheel: (w) => scene.orbit.zoomBy(Math.pow(0.9, w.angleDelta.y / 120))
        }
    }

    Pane {
        id: panel
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
        width: 380
        padding: 10
        ScrollView {
            anchors.fill: parent
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                spacing: 4
                Label { text: "Surgical planning screen"; font.bold: true; font.pixelSize: 16 }
                Label {
                    Layout.fillWidth: true; wrapMode: Text.Wrap
                    text: knee.ready ? "Every item below is one MVX visualization primitive. Toggle them, change their parameters and drag the gizmo handles in the 3D view." : knee.error
                }
                Label { text: "Tool"; font.bold: true }
                RowLayout {
                    RadioButton { text: "Navigate / gizmo"; checked: true; onClicked: { root.tool = 0; root.pendingPoint = null } }
                    RadioButton { text: "Landmark"; onClicked: { root.tool = 1; root.pendingPoint = null } }
                    RadioButton { text: "Measure"; onClicked: { root.tool = 2; root.pendingPoint = null } }
                }
                Button { text: "Clear landmarks, measurements and probe points"; onClicked: root.clearUser() }
                Label { text: "Bone opacity" }
                Slider { id: boneOpacity; Layout.fillWidth: true; from: 0.1; to: 1; value: 1 }
                CheckBox { id: chkLandmarks; text: "Landmarks (PointView)"; checked: true }
                CheckBox { id: chkAxes; text: "Mechanical axes (LineView)"; checked: true }
                CheckBox { id: chkTrajectory; text: "Trajectory (PolylineView)"; checked: true }
                CheckBox { id: chkPlane; text: "Resection plane (PlaneView)"; checked: true }
                CheckBox { id: chkArrow; text: "Correction arrow (ArrowView)"; checked: true }
                CheckBox { id: chkText; text: "Labels and HUD (TextView)"; checked: true }
                CheckBox { id: chkProbe; text: "Probe points (PointCloudView)"; checked: true }
                CheckBox { id: heatCheck; text: "Registration heat map (ScalarFieldView)" }
                CheckBox { id: chkImplant; text: "Implant + gizmo (TransformGizmo)"; checked: true }
                CheckBox { id: chkMarker; text: "Orientation marker"; checked: true }
                CheckBox { id: chkMeasures; text: "Measurements (MeasurementView)"; checked: true }
                CheckBox { id: chkCrosshair; text: "Crosshair (CrosshairView)" }

                Label { text: "Resection plane"; font.bold: true; topPadding: 8 }
                Label { text: "Depth " + root.resectionDepth.toFixed(1) + " mm" }
                Slider { Layout.fillWidth: true; from: 0; to: 20; value: root.resectionDepth; onMoved: root.resectionDepth = value }
                Label { text: "Varus / valgus " + root.varus.toFixed(1) + "°" }
                Slider { Layout.fillWidth: true; from: -8; to: 8; value: root.varus; onMoved: root.varus = value }

                Label { text: "Axes: dash (px, 0 = solid)"; font.bold: true; topPadding: 8 }
                Slider { id: dash; Layout.fillWidth: true; from: 0; to: 30; value: 14 }

                Label { text: "Implant gizmo"; font.bold: true; topPadding: 8 }
                ComboBox { id: gizmoMode; Layout.fillWidth: true; model: ["Translate", "Rotate", "Scale"] }
                CheckBox { id: localCheck; text: "Local axes" }
                CheckBox { id: snapCheck; text: "Snap (5 mm / 15 deg)" }
                Button { text: "Reset implant"; onClicked: { implant.position = knee.kneeCenter.plus(Qt.vector3d(0, 0, -22)); gizmo.refresh() } }

                Label { text: "Probe points: " + probe.count; font.bold: true; topPadding: 8 }
                RowLayout {
                    Button { text: "Digitize 40 more"; onClicked: root.digitize(40) }
                    Button { text: "Clear"; onClicked: probe.clear() }
                }

                Label { text: "Heat map"; font.bold: true; topPadding: 8 }
                ComboBox { id: heatPalette; Layout.fillWidth: true; currentIndex: 3; model: ["Jet", "Viridis", "Turbo", "Cool-warm (signed)", "Heat"] }
                Label { text: "Range +-" + heatRange.value.toFixed(1) + " mm" }
                Slider { id: heatRange; Layout.fillWidth: true; from: 0.5; to: 8; value: 4 }
                Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: knee.heatSummary }

                Label { text: "Crosshair offset (mm)"; font.bold: true; topPadding: 8 }
                Slider { id: cx; Layout.fillWidth: true; from: -60; to: 60; value: 0 }
                Slider { id: cy; Layout.fillWidth: true; from: -60; to: 60; value: 0 }
                Slider { id: cz; Layout.fillWidth: true; from: -20; to: 100; value: 0 }

                RowLayout {
                    Button { text: "Frame knee"; onClicked: root.frameKnee() }
                    Button { text: "Frame whole leg"; onClicked: root.frameLeg() }
                }
            }
        }
    }
}
