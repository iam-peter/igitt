pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Igitt.Core
import IgittStyle as Styles

// A file through its history, like Perforce's Time-lapse View: pick a
// revision on the timeline; each line shows the revision that last
// changed it, shaded by age, with the lines this revision added, changed
// and removed in green, orange and red, as in its flow.
//
// A deleted line names the revision that had added it, a click away like
// any other. The arrow before a line peels its commit off there: what it
// replaced shows above, struck out and indented, to peel in turn. With
// the deleted lines hidden, a red seam is left where they were, which
// opens on a click.
//
// The time-lapse window shows it, and so does the History mode, below the
// graph, as its view of a file (embedded): with a way to a window of its
// own, and out again.
Item {
    id: view

    required property string workDir
    required property string path
    required property font monoFont

    readonly property var current: lapse.revision >= 0 && lapse.revision < lapse.revisionCount
                                   ? lapse.revisions[lapse.revision] : null
    readonly property color ageColor: Styles.TokenInterface.semantics.info_default
    readonly property alias timelapse: lapse
    // In sight: the window is active, or the mode shown; the arrow keys
    // step through the revisions only then
    property bool active: true
    // Below the History mode's graph rather than in a window
    property bool embedded: false

    signal popOutRequested()
    signal closeRequested()

    function step(delta: int) {
        lapse.revision = Math.max(0, Math.min(lapse.revisionCount - 1, lapse.revision + delta))
    }

    // The jumps a click on a line's blame made, to go back along: each
    // the revision it left and its line (0-based) that was clicked
    property var jumps: []
    // Lights up as the revision changes by a jump, then fades
    property real jumpGlow: 0

    // To the revision of a line's blame, at the line as it has it there
    function jumpTo(revision: int, line: real, fromLine: real) {
        if (revision !== lapse.revision) {
            jumps = jumps.concat([{revision: lapse.revision, line: fromLine}])
            lines.arriveAt(line)
            lapse.revision = revision
            glow.restart()
        } else {
            lines.arriveAt(line)
            lines.placeAgain()
        }
    }
    function jumpBack() {
        if (jumps.length === 0)
            return
        const last = jumps[jumps.length - 1]
        jumps = jumps.slice(0, -1)
        lines.arriveAt(last.line)
        lapse.revision = last.revision
        glow.restart()
    }

    SequentialAnimation {
        id: glow
        NumberAnimation { target: view; property: "jumpGlow"; to: 1; duration: 120 }
        PauseAnimation { duration: 500 }
        NumberAnimation { target: view; property: "jumpGlow"; to: 0; duration: 900; easing.type: Easing.InQuad }
    }

    Timelapse {
        id: lapse
        workDir: view.workDir
        path: view.path
    }

    Timer {
        id: player
        interval: 800
        repeat: true
        onTriggered: {
            if (lapse.revision >= lapse.revisionCount - 1)
                stop()
            else
                view.step(1)
        }
    }

    Shortcut {
        sequence: "Left"
        enabled: view.active
        onActivated: view.step(-1)
    }
    Shortcut {
        sequence: "Right"
        enabled: view.active
        onActivated: view.step(1)
    }
    Shortcut {
        sequence: "Alt+Left"
        enabled: view.active && view.jumps.length > 0
        onActivated: view.jumpBack()
    }
    Shortcut {
        sequence: "Home"
        enabled: view.active
        onActivated: lapse.revision = 0
    }
    Shortcut {
        sequence: "End"
        enabled: view.active
        onActivated: lapse.revision = lapse.revisionCount - 1
    }

    // Below the graph, Escape goes back to the diff, unless it is typing
    // somewhere (a text field has its own use for it)
    Shortcut {
        sequence: "Escape"
        enabled: view.embedded && view.active
                 && !(view.Window.activeFocusItem && view.Window.activeFocusItem.inputMethodComposing !== undefined)
        onActivated: view.closeRequested()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // Below the graph, where the diff otherwise is: what this is, of
        // which file, and the way back
        Rectangle {
            objectName: "timelapseTitle"
            Layout.fillWidth: true
            visible: view.embedded
            implicitHeight: titleRow.implicitHeight + 8
            color: Qt.alpha(view.ageColor, 0.14)

            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: 1
                color: Qt.alpha(view.ageColor, 0.5)
            }
            RowLayout {
                id: titleRow

                anchors.fill: parent
                anchors.leftMargin: 10
                anchors.rightMargin: 6
                spacing: 8

                Icon {
                    name: "history"
                    color: view.ageColor
                }
                Label {
                    text: qsTr("Time-lapse")
                    font.bold: true
                    color: view.ageColor
                }
                Label {
                    Layout.fillWidth: true
                    text: view.path
                    textFormat: Text.PlainText
                    font.family: view.monoFont.family
                    elide: Text.ElideMiddle
                }
                IconButton {
                    objectName: "timelapsePopOut"
                    iconName: "external-link"
                    text: qsTr("Open in Window")
                    onClicked: view.popOutRequested()
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: qsTr("Move the time-lapse into a window of its own, and show the diff here again")
                }
                IconButton {
                    objectName: "timelapseClose"
                    iconName: "x"
                    text: qsTr("Back to Diff")
                    onClicked: view.closeRequested()
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: qsTr("Close the time-lapse and show the diff of the selected commit, with every commit in the graph (Esc)")
                }
            }
        }

        ToolBar {
            Layout.fillWidth: true
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 6
                anchors.rightMargin: 6

                IconButton {
                    iconName: "skip-back"
                    enabled: lapse.revision > 0
                    onClicked: lapse.revision = 0
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("First revision (Home)")
                }
                IconButton {
                    iconName: "step-back"
                    enabled: lapse.revision > 0
                    onClicked: view.step(-1)
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Previous revision (Left)")
                }
                IconButton {
                    iconName: player.running ? "pause" : "play"
                    enabled: lapse.revisionCount > 1
                    onClicked: {
                        if (player.running) {
                            player.stop()
                        } else {
                            if (lapse.revision >= lapse.revisionCount - 1)
                                lapse.revision = 0
                            player.start()
                        }
                    }
                    ToolTip.visible: hovered
                    ToolTip.text: player.running ? qsTr("Pause") : qsTr("Play through the revisions")
                }
                IconButton {
                    iconName: "step-forward"
                    enabled: lapse.revision < lapse.revisionCount - 1
                    onClicked: view.step(1)
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Next revision (Right)")
                }
                IconButton {
                    iconName: "skip-forward"
                    enabled: lapse.revision < lapse.revisionCount - 1
                    onClicked: lapse.revision = lapse.revisionCount - 1
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Newest revision (End)")
                }
                Label {
                    text: lapse.revisionCount > 0 ? qsTr("Revision %1 of %2").arg(lapse.revision + 1).arg(lapse.revisionCount)
                                                  : ""
                }
                BusyIndicator {
                    implicitWidth: 22
                    implicitHeight: 22
                    padding: 1
                    running: lapse.busy
                    visible: running
                }
                Item {
                    Layout.fillWidth: true
                }
                CheckBox {
                    id: showFlow
                    objectName: "showFlow"
                    styles: [Styles.ToggleStyle.small]
                    text: qsTr("Flow")
                    onToggled: {
                        if (checked)
                            lapse.loadFlow()
                    }
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: qsTr("Show how the lines flow from revision to revision, each revision with its own changes on its bar: added in green, edited in orange, removed in red")
                }
                CheckBox {
                    id: showTrail
                    objectName: "showTrail"
                    styles: [Styles.ToggleStyle.small]
                    text: qsTr("Trail")
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: qsTr("Follow the blame back from this revision: click a line to bring in the commit that last changed it, then a line of that commit for the blame of the file before it")
                }
                CheckBox {
                    id: evenSpacing
                    styles: [Styles.ToggleStyle.small]
                    text: qsTr("Even spacing")
                    ToolTip.visible: hovered
                    ToolTip.delay: 500
                    ToolTip.text: qsTr("Space the revisions evenly instead of by date")
                }
                CheckBox {
                    styles: [Styles.ToggleStyle.small]
                    text: qsTr("Show deleted lines")
                    checked: lapse.showDeleted
                    onToggled: lapse.showDeleted = checked
                }
                // Legend for the age shading.
                Label {
                    text: qsTr("older")
                    opacity: 0.7
                }
                Rectangle {
                    implicitWidth: 80
                    implicitHeight: 10
                    gradient: Gradient {
                        orientation: Gradient.Horizontal
                        GradientStop { position: 0; color: Qt.alpha(view.ageColor, 0.1) }
                        GradientStop { position: 1; color: Qt.alpha(view.ageColor, 0.95) }
                    }
                }
                Label {
                    text: qsTr("newer")
                    opacity: 0.7
                }
            }
        }


        // The revisions along a timeline, oldest on the left.
        Pane {
            Layout.fillWidth: true
            padding: 8

            ColumnLayout {
                anchors.fill: parent
                spacing: 2

                RevisionTimeline {
                    id: timeline

                    objectName: "revisionTimeline"
                    Layout.fillWidth: true
                    implicitHeight: 54
                    times: lapse.revisions.map(r => r.time)
                    authors: lapse.revisions.map(r => r.author)
                    current: lapse.revision
                    evenSpacing: evenSpacing.checked
                    lineColor: Styles.TokenInterface.semantics.stroke_subtle
                    highlightColor: Styles.TokenInterface.semantics.primary_default
                    textColor: Styles.TokenInterface.semantics.text_muted
                    onRevisionRequested: revision => lapse.revision = revision

                    ToolTip {
                        readonly property var revision: timeline.hoveredRevision >= 0
                                                        ? lapse.revisions[timeline.hoveredRevision] : null
                        visible: revision !== null
                        x: timeline.xOf(timeline.hoveredRevision) - width / 2
                        y: -height - 4
                        text: revision ? `${revision.shortSha} · ${revision.author} · ${revision.date}\n${revision.subject}`
                                       : ""
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: view.current !== null

                    Label {
                        text: view.current ? view.current.shortSha : ""
                        font.family: view.monoFont.family
                        font.bold: true
                        leftPadding: 3
                        rightPadding: 3
                        background: Rectangle {
                            radius: 3
                            color: Qt.alpha(Styles.TokenInterface.semantics.warning_default, 0.45 * view.jumpGlow)
                        }
                    }
                    Label {
                        text: view.current ? `${view.current.author} · ${view.current.date}` : ""
                        opacity: 0.8
                    }
                    Label {
                        Layout.fillWidth: true
                        text: view.current ? view.current.subject : ""
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        font.bold: true
                    }
                    Label {
                        visible: view.current !== null && view.current.path !== view.path
                        text: view.current ? qsTr("as %1").arg(view.current.path) : ""
                        opacity: 0.7
                    }
                    // The way back from a jump by blame
                    Button {
                        readonly property var from: view.jumps.length > 0 ? view.jumps[view.jumps.length - 1] : null

                        objectName: "jumpBack"
                        visible: from !== null
                        flat: true
                        icon.source: Icons.source("undo-2")
                        icon.color: palette.buttonText
                        text: from ? qsTr("Back to %1, line %2").arg(lapse.revisions[from.revision].shortSha.substring(0, 8))
                                                                    .arg(Math.floor(from.line) + 1)
                                   : ""
                        onClicked: view.jumpBack()
                        ToolTip.visible: hovered
                        ToolTip.delay: 500
                        ToolTip.text: qsTr("Back to the revision you followed a line from (Alt+Left)")
                    }
                }
            }
        }

        // The file's history as a Sankey diagram: a node per revision, as
        // long as the file then, and the lines flowing between them
        Pane {
            id: flowPane

            Layout.fillWidth: true
            // Below the graph, room is short: the flow leaves the lines some
            Layout.preferredHeight: view.embedded ? Math.min(300, view.height * 0.45) : 300
            visible: showFlow.checked
            padding: 8

            // Keeps the node of the revision shown in sight
            function follow() {
                const x = flow.xOf(lapse.revision)
                if (x < 40)
                    flow.scroll = Math.max(0, flow.scroll + x - 40)
                else if (x > flow.width - 40)
                    flow.scroll = Math.min(flow.maxScroll, flow.scroll + x - flow.width + 40)
            }

            ColumnLayout {
                anchors.fill: parent
                spacing: 2

                FileFlowChart {
                    id: flow

                    readonly property real maxScroll: Math.max(0, contentWidth - width)

                    objectName: "fileFlow"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    steps: lapse.flow
                    labels: lapse.revisions.map(r => r.shortSha.substring(0, 7))
                    current: lapse.revision
                    // Spread over the width, until zoomed by hand
                    spacing: Math.max(48, fittingSpacing)
                    keptColor: Styles.TokenInterface.semantics.text_muted
                    addedColor: Styles.TokenInterface.semantics.success_default
                    removedColor: Styles.TokenInterface.semantics.danger_default
                    changedColor: Styles.TokenInterface.semantics.warning_default
                    nodeColor: Styles.TokenInterface.semantics.text_muted
                    currentColor: view.ageColor
                    textColor: Styles.TokenInterface.semantics.text_muted
                    onRevisionRequested: revision => lapse.revision = revision
                    // The lines in sight in the code, on the current node
                    viewStart: lines.lineSpan.start
                    viewEnd: lines.lineSpan.end
                    onLineRequested: line => lines.center(lapse.rowOf(line))
                    // At first, the newest revisions
                    onStepsChanged: scroll = maxScroll

                    // The wheel scrolls through the revisions, with Ctrl
                    // it zooms, keeping the revision under the pointer
                    WheelHandler {
                        target: null
                        onWheel: event => {
                            const delta = event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x
                            if (event.modifiers & Qt.ControlModifier) {
                                const at = (event.x + flow.scroll) / flow.spacing
                                flow.spacing = flow.spacing * (delta > 0 ? 1.15 : 1 / 1.15)
                                flow.scroll = Math.max(0, Math.min(flow.maxScroll, at * flow.spacing - event.x))
                            } else {
                                flow.scroll = Math.max(0, Math.min(flow.maxScroll, flow.scroll - delta))
                            }
                        }
                    }
                    ToolTip {
                        readonly property var revision: flow.hoveredRevision >= 0
                                                        ? lapse.revisions[flow.hoveredRevision] : null
                        readonly property var step: flow.hoveredRevision >= 0 ? lapse.flow[flow.hoveredRevision] : null
                        visible: revision !== null && step !== undefined && step !== null
                        x: flow.xOf(flow.hoveredRevision) + 12
                        y: 0
                        text: revision && step
                              ? `${revision.shortSha} · ${revision.author} · ${revision.date}\n${revision.subject}\n`
                                + qsTr("+%1 −%2, %n line(s)", "", step.lines).arg(step.added).arg(step.removed)
                              : ""
                    }
                }
                ScrollBar {
                    Layout.fillWidth: true
                    orientation: Qt.Horizontal
                    policy: flow.contentWidth > flow.width ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                    size: flow.width / Math.max(1, flow.contentWidth)
                    position: flow.scroll / Math.max(1, flow.contentWidth)
                    onPositionChanged: {
                        if (active)
                            flow.scroll = Math.max(0, Math.min(flow.maxScroll, position * flow.contentWidth))
                    }
                }
            }
            BusyIndicator {
                anchors.centerIn: parent
                running: showFlow.checked && lapse.flow.length === 0 && lapse.revisionCount > 0
                visible: running
            }
            Connections {
                target: lapse
                function onRevisionChanged() {
                    flowPane.follow()
                }
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.margins: 12
            visible: lapse.error !== ""
            text: lapse.error
            wrapMode: Text.Wrap
            color: Styles.TokenInterface.semantics.danger_default
        }

        // In place of the lines: the blame of this revision, followed back
        Loader {
            Layout.fillWidth: true
            Layout.fillHeight: true
            active: showTrail.checked
            visible: active
            sourceComponent: BlameTrailView {
                objectName: "blameTrail"
                workDir: view.workDir
                monoFont: view.monoFont
                sha: view.current ? view.current.sha : ""
                path: view.current ? view.current.path : ""
                active: view.active
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !showTrail.checked
            spacing: 0

            ListView {
                id: lines

                readonly property real rowHeight: metrics.height + 4
                // The rows in sight, fractional as it scrolls, and the lines of
                // the file they are, which differ by the deleted lines shown
                readonly property real firstRow: Math.max(0, (contentY - originY) / rowHeight)
                readonly property real rowsInSight: Math.min(height / rowHeight, Math.max(0, count - firstRow))
                // (rows read again with every revision, as the lines change)
                readonly property var lineSpan: ({rows: lapse.changes.length, start: lapse.lineAt(firstRow),
                                                  end: lapse.lineAt(firstRow + rowsInSight)})

                // Scrolls row `row` to the middle, as far as it goes
                function center(row: real) {
                    const top = row * rowHeight - height / 2
                    contentY = originY + Math.max(0, Math.min(contentHeight - height, top))
                }

                // The revision whose lines are shown, and the line of it at
                // the top while another one is on its way: going between
                // revisions keeps that line at the top, where it is in the
                // next (Timelapse::mapLine()), instead of the start
                property int shownRevision: -1
                property real keptLine: -1
                // Where a jump goes: the line (0-based) of the revision on
                // its way, to center and light up, in place of keptLine
                property real arrivingLine: -1
                // The line arrived at, marked until the revision changes
                // otherwise, and its light, fading
                property real markedLine: -1
                property real markLight: 0

                function arriveAt(line: real) {
                    arrivingLine = line
                }

                SequentialAnimation {
                    id: markFade
                    NumberAnimation { target: lines; property: "markLight"; to: 1; duration: 100 }
                    PauseAnimation { duration: 700 }
                    NumberAnimation { target: lines; property: "markLight"; to: 0.25; duration: 1200; easing.type: Easing.InQuad }
                }

                function keepPlace() {
                    if (keptLine < 0 && shownRevision >= 0 && count > 0)
                        keptLine = lapse.lineAt(firstRow)
                }
                function placeAgain() {
                    if (arrivingLine >= 0) {
                        const line = Math.floor(arrivingLine)
                        Qt.callLater(() => {
                            center(lapse.rowOf(line) + 0.5)
                            markedLine = line
                            markFade.restart()
                        })
                    } else if (keptLine >= 0) {
                        const line = lapse.mapLine(shownRevision, lapse.revision, keptLine)
                        // Once the new lines are laid out
                        Qt.callLater(() => {
                            const top = lapse.rowOf(line) * rowHeight
                            contentY = originY + Math.max(0, Math.min(Math.max(0, contentHeight - height), top))
                        })
                    }
                    shownRevision = lapse.revision
                    keptLine = -1
                    arrivingLine = -1
                }

                Connections {
                    target: lapse
                    function onRevisionChanged() {
                        lines.keepPlace()
                        // Not by a jump: nothing to mark
                        if (lines.arrivingLine < 0)
                            lines.markedLine = -1
                    }
                    function onShowDeletedChanged() {
                        lines.keepPlace()
                    }
                    function onChangesChanged() {
                        lines.placeAgain()
                    }
                    // Another file: from its start
                    function onRevisionsChanged() {
                        lines.shownRevision = -1
                        lines.keptLine = -1
                        lines.arrivingLine = -1
                        lines.markedLine = -1
                        view.jumps = []
                    }
                }

                objectName: "timelapseLines"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: lapse
                boundsBehavior: Flickable.StopAtBounds
                boundsMovement: Flickable.StopAtBounds
                flickableDirection: Flickable.AutoFlickIfNeeded
                contentWidth: Math.max(width, 1600)
                ScrollBar.vertical: ScrollBar {}
                ScrollBar.horizontal: ScrollBar {}

                FontMetrics {
                    id: metrics
                    font: view.monoFont
                }

                delegate: Rectangle {
                    id: line

                    required property bool deleted
                    required property string text
                    required property int lineNo
                    required property int revision
                    required property string shortSha
                    required property string author
                    required property real age
                    required property int change // LineChange: kept, removed, added, changed
                    required property int depth // the layers below the file
                    required property bool peeled
                    required property bool lowest
                    required property int seam
                    required property bool openSeam
                    required property int origLine
                    required property int index

                    // Has an origin to go to and to peel
                    readonly property bool blamed: line.shortSha !== ""
                    // Where a jump by blame arrived
                    readonly property bool marked: !line.deleted && line.lineNo - 1 === lines.markedLine

                    width: lines.contentWidth
                    height: metrics.height + 4
                    // A layer below, not of this revision's doing: grey
                    color: line.depth > 0 && line.change === 0
                           ? Qt.alpha(Styles.TokenInterface.semantics.text_muted, 0.14)
                           : [Qt.alpha(view.ageColor, 0.06 * line.age),
                              Styles.TokenInterface.semantics.diff_removed,
                              Styles.TokenInterface.semantics.diff_added,
                              Styles.TokenInterface.semantics.diff_changed][line.change]

                    HoverHandler {
                        id: rowHover
                    }

                    Row {
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 0

                        // Age bar: the newer the revision, the stronger.
                        Rectangle {
                            width: 6
                            height: line.height
                            color: Qt.alpha(view.ageColor, 0.1 + 0.85 * line.age)
                        }
                        // Peels the line's commit off, or puts it back
                        Item {
                            objectName: "peel"
                            width: 18
                            height: line.height

                            Icon {
                                anchors.centerIn: parent
                                visible: line.blamed && (line.peeled || rowHover.hovered)
                                name: line.peeled ? "chevron-down" : "chevron-right"
                                size: 14
                                opacity: line.lowest ? 0.25 : peelHover.hovered || line.peeled ? 1 : 0.6
                                color: Styles.TokenInterface.semantics.text_default
                            }
                            HoverHandler {
                                id: peelHover
                                enabled: line.blamed
                                cursorShape: line.lowest ? Qt.ArrowCursor : Qt.PointingHandCursor
                            }
                            TapHandler {
                                enabled: line.blamed && !line.lowest
                                onTapped: lapse.peel(line.index)
                            }
                            ToolTip.visible: peelHover.hovered
                            ToolTip.delay: 500
                            ToolTip.text: line.lowest ? qsTr("Nothing below: %1 added this where nothing was").arg(line.shortSha)
                                          : line.peeled ? qsTr("Hide what %1 replaced here").arg(line.shortSha)
                                          : qsTr("Show what %1 replaced here").arg(line.shortSha)
                        }
                        // Blame: click to go to that revision; of a deleted
                        // line, the one that had added it.
                        Label {
                            objectName: "blame"
                            width: 210
                            leftPadding: 6
                            text: line.blamed ? `${line.shortSha}  ${line.author}` : qsTr("deleted here")
                            font.family: view.monoFont.family
                            font.pointSize: view.monoFont.pointSize - 1
                            elide: Text.ElideRight
                            opacity: line.revision === lapse.revision || blameHover.hovered ? 1 : 0.65
                            font.underline: blameHover.hovered && line.revision >= 0
                            color: blameHover.hovered && line.revision >= 0 ? Styles.TokenInterface.semantics.text_link : Styles.TokenInterface.semantics.text_default

                            HoverHandler {
                                id: blameHover
                                cursorShape: line.revision >= 0 ? Qt.PointingHandCursor : Qt.ArrowCursor
                            }
                            TapHandler {
                                enabled: line.revision >= 0
                                onTapped: view.jumpTo(line.revision, line.origLine - 1, lapse.lineAt(line.index))
                            }
                            ToolTip.visible: blameHover.hovered && line.revision >= 0
                            ToolTip.delay: 400
                            ToolTip.text: {
                                if (line.revision < 0)
                                    return ""
                                const r = lapse.revisions[line.revision]
                                const what = line.deleted ? qsTr("Written in %1 · %2 · %3") : qsTr("Last changed in %1 · %2 · %3")
                                return what.arg(r.shortSha).arg(r.author).arg(r.date) + "\n" + r.subject + "\n"
                                       + (line.revision === lapse.revision ? qsTr("This revision: click to show the line")
                                                                          : qsTr("Click to go to revision %1 of %2, at this line")
                                                                            .arg(line.revision + 1).arg(lapse.revisionCount))
                            }
                        }
                        Label {
                            objectName: "lineNo"
                            width: 50
                            rightPadding: 8
                            horizontalAlignment: Text.AlignRight
                            text: line.deleted ? (line.openSeam ? "−" : "") : line.lineNo
                            font: view.monoFont
                            color: Styles.TokenInterface.semantics.text_muted

                            HoverHandler {
                                id: closeHover
                                enabled: line.openSeam
                                cursorShape: Qt.PointingHandCursor
                            }
                            TapHandler {
                                enabled: line.openSeam
                                onTapped: lapse.toggleSeam(line.index)
                            }
                            ToolTip.visible: closeHover.hovered
                            ToolTip.delay: 500
                            ToolTip.text: qsTr("Hide these deleted lines again")
                        }
                        // A step in for each layer down
                        Item {
                            width: 16 * line.depth
                            height: line.height

                            Repeater {
                                model: line.depth
                                Rectangle {
                                    required property int index
                                    x: 16 * index + 5
                                    width: 2
                                    height: line.height
                                    color: Qt.alpha(Styles.TokenInterface.semantics.text_muted, 0.5)
                                }
                            }
                        }
                        Text {
                            text: line.text.replace(/\t/g, "    ")
                            textFormat: Text.PlainText
                            font.family: view.monoFont.family
                            font.pointSize: view.monoFont.pointSize
                            font.strikeout: line.deleted
                            color: Styles.TokenInterface.semantics.text_default
                        }
                    }

                    // The line a jump by blame arrived at: lit up, then
                    // marked at its edge
                    Rectangle {
                        objectName: "jumpMark"
                        visible: line.marked
                        anchors.fill: parent
                        color: Qt.alpha(Styles.TokenInterface.semantics.warning_default, 0.35 * lines.markLight)
                        border.width: lines.markLight > 0.5 ? 1 : 0
                        border.color: Styles.TokenInterface.semantics.warning_default

                        Rectangle {
                            width: 6
                            height: parent.height
                            color: Styles.TokenInterface.semantics.warning_default
                        }
                    }

                    // Where deleted lines are hidden before this line
                    Rectangle {
                        objectName: "seam"
                        visible: line.seam > 0
                        width: parent.width
                        height: 2
                        color: Styles.TokenInterface.semantics.danger_default

                        Item {
                            y: -3
                            width: lines.width
                            height: 8

                            HoverHandler {
                                id: seamHover
                                cursorShape: Qt.PointingHandCursor
                            }
                            // Alone: not the blame below it as well
                            TapHandler {
                                gesturePolicy: TapHandler.WithinBounds
                                onTapped: lapse.toggleSeam(line.index)
                            }
                            ToolTip.visible: seamHover.hovered
                            ToolTip.delay: 300
                            ToolTip.text: qsTr("%n line(s) deleted here: click to show", "", line.seam)
                        }
                    }
                }

                // The lines deleted at the end of the file, hidden
                footer: Rectangle {
                    objectName: "seamAtEnd"
                    width: lines.contentWidth
                    height: lapse.seamAtEnd > 0 ? 6 : 0
                    visible: height > 0
                    color: Styles.TokenInterface.semantics.danger_default

                    HoverHandler {
                        id: endSeamHover
                        cursorShape: Qt.PointingHandCursor
                    }
                    TapHandler {
                        onTapped: lapse.toggleSeam(lapse.changes.length)
                    }
                    ToolTip.visible: endSeamHover.hovered
                    ToolTip.delay: 300
                    ToolTip.text: qsTr("%n line(s) deleted here: click to show", "", lapse.seamAtEnd)
                }
            }

            // The whole file beside its lines: what the revision added, changed
            // and removed, and the rows in sight
            ChangeMinimap {
                objectName: "changeMinimap"
                Layout.fillHeight: true
                Layout.preferredWidth: 14
                changes: lapse.changes
                hiddenRemovals: lapse.hiddenRemovals
                firstVisible: lines.firstRow
                visibleCount: lines.rowsInSight
                addedColor: Styles.TokenInterface.semantics.success_default
                removedColor: Styles.TokenInterface.semantics.danger_default
                changedColor: Styles.TokenInterface.semantics.warning_default
                bandColor: Styles.TokenInterface.semantics.text_muted
                onRowRequested: row => lines.center(row)
            }
        }
    }
}
