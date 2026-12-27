import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import MVX.QtQuick 1.0

Window {
    id: root
    width: 1300; height: 840; visible: true
    title: "MVX segmentation"
    color: "black"

    property var inspection: ({})
    property var picked: ({})
    property string statistics: ""

    Session { id: session }
    LabelVolume { id: labels; objectName: "labels"; session: session }

    function vec(v) { return v.x.toFixed(1) + " " + v.y.toFixed(1) + " " + v.z.toFixed(1) }
    function describe(hit) {
        if (hit.labelId === undefined && hit.patientPosition === undefined)
            return "-"
        let s = hit.labelId ? (hit.labelName || "unnamed") + " (id " + hit.labelId + ")" : "background"
        if (hit.patientPosition !== undefined)
            s += "\npatient " + vec(hit.patientPosition) + " mm"
        if (hit.voxelIndex !== undefined)
            s += "\nvoxel " + hit.voxelIndex.join(" ")
        if (hit.sourceVoxelIndex !== undefined)
            s += "\nCT voxel " + hit.sourceVoxelIndex.join(" ")
        if (hit.value !== undefined)
            s += "\n" + hit.value.toFixed(0) + " HU"
        return s
    }

    component View: SegmentationView {
        property string caption
        Layout.fillWidth: true
        Layout.fillHeight: true
        labelVolume: labels
        onInspectionChanged: root.inspection = inspection
        onSelected: (hit) => root.picked = hit
        Text { x: 8; y: 6; color: "white"; text: parent.caption }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        GridLayout {
            columns: 2
            rowSpacing: 2; columnSpacing: 2
            Layout.fillWidth: true
            Layout.fillHeight: true
            View { id: axial; orientation: SegmentationView.Axial; caption: "Axial" }
            View { orientation: SegmentationView.Coronal; caption: "Coronal" }
            View { orientation: SegmentationView.Sagittal; caption: "Sagittal" }
            View {
                id: spatial
                orientation: SegmentationView.ThreeD
                caption: "3D"
                pickPolicy: policy.currentIndex === 1 ? 2 : 0
            }
        }

        Pane {
            Layout.preferredWidth: 340
            Layout.fillHeight: true
            ColumnLayout {
                anchors.fill: parent
                spacing: 6

                Label { text: "Under the pointer"; font.bold: true }
                Label { text: root.describe(root.inspection); font.family: "monospace" }
                Label { text: "Selected"; font.bold: true }
                Label { text: root.describe(root.picked); font.family: "monospace" }

                Label { text: "Structures"; font.bold: true }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: labels.labels
                    delegate: ColumnLayout {
                        id: row
                        required property int index
                        required property var labelId
                        required property string labelName
                        required property color labelColor
                        required property real labelOpacity
                        required property bool labelVisible
                        required property bool labelPickable
                        width: ListView.view.width
                        RowLayout {
                            Rectangle {
                                width: 18; height: 18; color: row.labelColor
                                TapHandler { onTapped: colors.open() }
                            }
                            Label {
                                Layout.fillWidth: true
                                text: row.labelName || ("label " + row.labelId)
                                font.bold: labels.selectedLabel === row.labelId
                                TapHandler { onTapped: labels.selectedLabel = row.labelId }
                            }
                            CheckBox {
                                text: "show"; checked: row.labelVisible
                                onToggled: labels.labels.edit(row.index, "labelVisible", checked)
                            }
                            CheckBox {
                                text: "pick"; checked: row.labelPickable
                                onToggled: labels.labels.edit(row.index, "labelPickable", checked)
                            }
                        }
                        Slider {
                            Layout.fillWidth: true
                            value: row.labelOpacity
                            onMoved: labels.labels.edit(row.index, "labelOpacity", value)
                        }
                        ColorDialog {
                            id: colors
                            selectedColor: row.labelColor
                            onAccepted: labels.labels.edit(row.index, "labelColor", selectedColor)
                        }
                    }
                }

                CheckBox { text: "Outlines only"; onToggled: labels.boundaryOnly = checked }
                CheckBox { text: "Show CT"; checked: true; onToggled: labels.imageVisible = checked }
                RowLayout {
                    Label { text: "Overlay" }
                    Slider { Layout.fillWidth: true; value: 1; onMoved: labels.overlayOpacity = value }
                }
                RowLayout {
                    Label { text: "3D pick" }
                    ComboBox { id: policy; Layout.fillWidth: true; model: ["first visible region", "first boundary"] }
                }
                Label { text: root.statistics; font.family: "monospace" }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: "click: select   wheel: scroll a plane, zoom 3D   drag: orbit 3D"
                }
            }
        }
    }

    Timer {
        interval: 500; running: true; repeat: true
        onTriggered: {
            const s = axial.pickingStatistics()
            const t = spatial.pickingStatistics()
            if (s.completed === undefined || t.completed === undefined)
                return
            root.statistics = "picks axial " + s.completed + ", 3D " + t.completed
                + "\n3D GPU " + Math.max(t.gpuMilliseconds, 0).toFixed(3) + " ms, latency " + t.latencyMilliseconds.toFixed(1) + " ms"
        }
    }
}
