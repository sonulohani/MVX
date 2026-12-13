import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import MVX.QtQuick 1.0
import StreamingViewer 1.0

Window {
    id: root
    width: 1400; height: 880; visible: true
    title: "MVX volume streaming"
    color: "black"

    Session { id: viewSession }

    StreamingController {
        id: sc
        session: viewSession
    }

    readonly property var stats: sc.stats
    function stat(name, fallback) { return stats[name] !== undefined ? stats[name] : fallback }
    readonly property bool active: stats.active === true

    SceneWindow {
        id: view
        anchors { left: panel.right; right: parent.right; top: parent.top; bottom: parent.bottom }
        session: viewSession
    }

    // a hint while bricks are still arriving
    Label {
        anchors { right: view.right; top: view.top; margins: 12 }
        visible: root.active && !root.stats.settled
        text: "streaming … " + root.stats.pending + " bricks pending"
        color: "#ffd479"
        font.bold: true
    }
    Label {
        anchors { horizontalCenter: view.horizontalCenter; bottom: view.bottom; margins: 12 }
        text: "left drag: orbit   right drag: pan   wheel: zoom (finer bricks stream in where you look)"
        color: "#99ffffff"
    }

    Pane {
        id: panel
        width: 360
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom }
        padding: 12
        background: Rectangle { color: "#202226" }

        ScrollView {
            anchors.fill: parent
            contentWidth: availableWidth
            ColumnLayout {
                width: parent.width
                spacing: 6

                Label { text: "Dataset"; font.bold: true; color: "white" }
                ComboBox {
                    Layout.fillWidth: true
                    model: sc.datasetNames
                    currentIndex: sc.dataset
                    onActivated: (i) => sc.dataset = i
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: "#bbb"
                    text: sc.loading ? "loading …" : (sc.error !== "" ? sc.error : sc.info)
                }

                Label {
                    text: "GPU cache: " + Math.round(cacheSlider.value) + " MiB"
                    font.bold: true; color: "white"; Layout.topMargin: 8
                }
                Slider {
                    id: cacheSlider
                    Layout.fillWidth: true
                    from: 8; to: 1024; stepSize: 8
                    value: sc.cacheMegabytes
                    // changing the cache rebuilds it, so apply on release
                    onPressedChanged: if (!pressed) sc.cacheMegabytes = Math.round(value)
                }
                Label {
                    Layout.fillWidth: true; wrapMode: Text.Wrap; color: "#bbb"
                    text: "The most video memory the volume may use. It can be a tiny fraction of the volume: the view is coarsened to fit."
                }

                Label {
                    text: "Level of detail bias: " + lodSlider.value.toFixed(2)
                    font.bold: true; color: "white"; Layout.topMargin: 8
                }
                Slider {
                    id: lodSlider
                    Layout.fillWidth: true
                    from: 0.5; to: 8; value: sc.lodBias
                    onMoved: sc.lodBias = value
                }
                Label {
                    Layout.fillWidth: true; wrapMode: Text.Wrap; color: "#bbb"
                    text: "1 = about one voxel per pixel. Larger is coarser and needs fewer bricks."
                }

                Label {
                    text: "Brick uploads per frame: " + uploadSlider.value
                    font.bold: true; color: "white"; Layout.topMargin: 8
                }
                Slider {
                    id: uploadSlider
                    Layout.fillWidth: true
                    from: 1; to: 32; stepSize: 1; value: sc.uploadsPerFrame
                    onMoved: sc.uploadsPerFrame = value
                }

                Label { text: "Look"; font.bold: true; color: "white"; Layout.topMargin: 8 }
                RowLayout {
                    Layout.fillWidth: true
                    ComboBox {
                        Layout.fillWidth: true
                        model: ["DVR", "MIP"]
                        currentIndex: sc.renderMode
                        onActivated: (i) => sc.renderMode = i
                    }
                    ComboBox {
                        Layout.fillWidth: true
                        enabled: sc.renderMode === StreamingController.Dvr
                        model: sc.presetNames
                        currentIndex: sc.preset
                        onActivated: (i) => sc.preset = i
                    }
                }
                CheckBox {
                    text: "Shaded"
                    checked: sc.shaded
                    enabled: sc.renderMode === StreamingController.Dvr
                    onToggled: sc.shaded = checked
                }
                Button { text: "Reset camera"; onClicked: sc.resetCamera() }

                Label { text: "Streaming"; font.bold: true; color: "white"; Layout.topMargin: 12 }
                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: 10
                    visible: root.active
                    Label { text: "Volume"; color: "#bbb" }
                    Label { text: root.stats.fullSize + " full resolution"; color: "white" }
                    Label { text: "GPU cache"; color: "#bbb" }
                    Label { text: root.stats.cacheSize + " (" + Number(root.stats.cacheShare).toPrecision(2) + " %)"; color: "white" }
                    Label { text: "Pyramid"; color: "#bbb" }
                    Label { text: root.stats.levels + " levels, " + root.stats.brickSize + "³ bricks"; color: "white" }
                    Label { text: "Slots used"; color: "#bbb" }
                    Label { text: root.stats.slotsUsed + " / " + root.stats.slotCount; color: "white" }
                    Label { text: "Bricks in view"; color: "#bbb" }
                    Label {
                        text: root.stats.wantedResident + " / " + root.stats.wanted + "  (" + root.stats.skipped + " invisible skipped)"
                        color: "white"
                    }
                    Label { text: "Resident per level"; color: "#bbb" }
                    Label { text: root.stats.perLevel; color: "white"; wrapMode: Text.Wrap; Layout.fillWidth: true }
                    Label { text: "Effective LOD bias"; color: "#bbb" }
                    Label {
                        text: Number(root.stats.effectiveLod).toFixed(2) + (root.stats.effectiveLod > sc.lodBias * 1.001 ? "  (coarsened to fit)" : "")
                        color: root.stats.effectiveLod > sc.lodBias * 1.001 ? "#ffd479" : "white"
                    }
                    Label { text: "Pending loads"; color: "#bbb" }
                    Label { text: root.stats.pending; color: "white" }
                    Label { text: "Bricks read"; color: "#bbb" }
                    Label { text: root.stats.loaded + "  (" + root.stats.uploaded + " uploaded)"; color: "white" }
                    Label { text: "Evictions"; color: "#bbb" }
                    Label { text: root.stats.evictions; color: "white" }
                }
                ProgressBar {
                    Layout.fillWidth: true
                    visible: root.active
                    from: 0; to: Math.max(root.stats.wanted, 1)
                    value: root.stats.wantedResident
                }
                Label { text: view.sceneError; color: "tomato"; visible: text !== ""; wrapMode: Text.Wrap; Layout.fillWidth: true }
                Label { text: view.error; color: "tomato"; visible: text !== ""; wrapMode: Text.Wrap; Layout.fillWidth: true }
            }
        }
    }
}
