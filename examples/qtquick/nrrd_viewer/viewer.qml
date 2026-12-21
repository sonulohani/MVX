import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import MVX.QtQuick 1.0
import NrrdViewer 1.0

Window {
    id: root
    width: 1500; height: 900; visible: true
    title: "MVX volume viewer (NRRD, NIfTI, DICOM)"
    color: "black"

    Session { id: volumeSession }
    Session { id: axialSession }
    Session { id: coronalSession }
    Session { id: sagittalSession }

    VolumeController {
        id: vc
        volumeSession: volumeSession
        axialSession: axialSession
        coronalSession: coronalSession
        sagittalSession: sagittalSession
        source: initialSource
    }

    // One slice view: the rendered plane, a title and a slider that scrolls through the slices.
    component SlicePane: Item {
        id: pane
        required property int plane          // VolumeController.Axial / Coronal / Sagittal
        required property string title
        required property Session session
        required property int sliceIndex
        required property int sliceCount

        SceneWindow {
            id: view
            anchors { left: parent.left; right: parent.right; top: parent.top; bottom: sliderRow.top }
            session: pane.session
            interactive: false
            onWidthChanged: vc.setViewport(pane.plane, width, height)
            onHeightChanged: vc.setViewport(pane.plane, width, height)

            WheelHandler {
                onWheel: (event) => vc.setSliceIndex(pane.plane, pane.sliceIndex + (event.angleDelta.y > 0 ? 1 : -1))
            }
        }

        Label {
            anchors { left: parent.left; top: parent.top; margins: 8 }
            text: pane.title
            color: "white"; font.bold: true
        }
        Label {
            anchors { right: parent.right; top: parent.top; margins: 8 }
            text: vc.loaded ? (pane.sliceIndex + 1) + " / " + pane.sliceCount : ""
            color: "white"
        }

        RowLayout {
            id: sliderRow
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: 36
            spacing: 8
            Slider {
                Layout.fillWidth: true
                Layout.leftMargin: 8; Layout.rightMargin: 8
                enabled: vc.loaded && pane.sliceCount > 1
                from: 0
                to: Math.max(pane.sliceCount - 1, 1)
                stepSize: 1
                snapMode: Slider.SnapAlways
                value: pane.sliceIndex
                onMoved: vc.setSliceIndex(pane.plane, Math.round(value))
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 2

        GridLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            columns: 2; rowSpacing: 2; columnSpacing: 2

            // 3D
            Item {
                Layout.fillWidth: true; Layout.fillHeight: true
                Layout.preferredWidth: 1; Layout.preferredHeight: 1
                SceneWindow {
                    anchors.fill: parent
                    session: volumeSession
                }
                Label {
                    anchors { left: parent.left; top: parent.top; margins: 8 }
                    text: "3D  (" + (vc.renderMode === VolumeController.Dvr ? "DVR" : "MIP") + ")"
                    color: "white"; font.bold: true
                }
            }

            SlicePane {
                Layout.fillWidth: true; Layout.fillHeight: true
                Layout.preferredWidth: 1; Layout.preferredHeight: 1
                plane: VolumeController.Axial; title: "Axial"
                session: axialSession; sliceIndex: vc.axialIndex; sliceCount: vc.axialCount
            }
            SlicePane {
                Layout.fillWidth: true; Layout.fillHeight: true
                Layout.preferredWidth: 1; Layout.preferredHeight: 1
                plane: VolumeController.Coronal; title: "Coronal"
                session: coronalSession; sliceIndex: vc.coronalIndex; sliceCount: vc.coronalCount
            }
            SlicePane {
                Layout.fillWidth: true; Layout.fillHeight: true
                Layout.preferredWidth: 1; Layout.preferredHeight: 1
                plane: VolumeController.Sagittal; title: "Sagittal"
                session: sagittalSession; sliceIndex: vc.sagittalIndex; sliceCount: vc.sagittalCount
            }
        }

        Pane {
            Layout.fillHeight: true
            Layout.preferredWidth: 300
            padding: 14

            ColumnLayout {
                anchors.fill: parent
                spacing: 10

                Label { text: "Volume"; font.bold: true; font.pixelSize: 16 }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: vc.loading ? "Loading..." : (vc.error !== "" ? vc.error : (vc.loaded ? vc.info : "No volume"))
                    color: vc.error !== "" ? "tomato" : palette.windowText
                }
                BusyIndicator { running: vc.loading; visible: vc.loading; Layout.alignment: Qt.AlignHCenter }

                MenuSeparator { Layout.fillWidth: true }
                Label { text: "Slices"; font.bold: true }
                CheckBox {
                    text: "Crosshair"
                    checked: vc.crosshair
                    onToggled: vc.crosshair = checked
                }
                Label { text: "Window width: " + Math.round(vc.windowWidth) }
                Slider {
                    Layout.fillWidth: true
                    enabled: vc.loaded
                    from: 1; to: Math.max(vc.maxValue - vc.minValue, 2)
                    value: vc.windowWidth
                    onMoved: vc.windowWidth = value
                }
                Label { text: "Window level: " + Math.round(vc.windowLevel) }
                Slider {
                    Layout.fillWidth: true
                    enabled: vc.loaded
                    from: vc.minValue; to: vc.maxValue
                    value: vc.windowLevel
                    onMoved: vc.windowLevel = value
                }

                MenuSeparator { Layout.fillWidth: true }
                Label { text: "3D view"; font.bold: true }
                ComboBox {
                    Layout.fillWidth: true
                    model: ["Direct volume rendering", "Maximum intensity projection"]
                    currentIndex: vc.renderMode
                    onActivated: (index) => vc.renderMode = index
                }
                ComboBox {
                    Layout.fillWidth: true
                    enabled: vc.renderMode === VolumeController.Dvr
                    model: vc.presetNames
                    currentIndex: vc.preset
                    onActivated: (index) => vc.preset = index
                }
                CheckBox {
                    text: "Gradient shading"
                    enabled: vc.renderMode === VolumeController.Dvr
                    checked: vc.shaded
                    onToggled: vc.shaded = checked
                }

                Button {
                    Layout.fillWidth: true
                    text: "Reset"
                    enabled: vc.loaded
                    onClicked: vc.reset()
                }
                Item { Layout.fillHeight: true }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    font.pixelSize: 11
                    opacity: 0.7
                    text: "3D: drag orbits, right-drag pans, wheel zooms.\nSlices: slider or wheel over the view."
                }
            }
        }
    }
}
