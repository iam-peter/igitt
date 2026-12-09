pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Igitt.Core
import IgittStyle as Styles

// A blame followed back, panel by panel: the file as a commit has it on
// the right; a click on a line brings in, from the left, the commit that
// last changed it, pushing the blame aside; a click on a line of that
// commit brings in the blame of the file before it, and so on, the trail
// growing to the left as it goes back in time.
Item {
    id: view

    required property string workDir
    required property font monoFont
    // Where the trail starts: the file as this commit has it
    property string sha
    property string path
    // In sight: Backspace takes the last step back only then
    property bool active: true

    readonly property int count: trail.count
    // A panel by itself fills the view; two share it, more scroll
    property real share: trail.count <= 1 ? 1 : 0.5
    readonly property real panelWidth: width * share
    // How far the view is moved towards the older panels on the left, in
    // panels
    property real scroll: 0
    readonly property real maxScroll: Math.max(0, trail.count - 2)

    // Not while the view is set up
    property bool settled: false

    Behavior on share {
        enabled: view.settled
        NumberAnimation { duration: 220; easing.type: Easing.OutCubic }
    }
    Behavior on scroll {
        enabled: view.settled
        NumberAnimation { duration: 220; easing.type: Easing.OutCubic }
    }
    onMaxScrollChanged: scroll = Math.min(scroll, maxScroll)

    function restart() {
        trail.clear()
        if (sha !== "" && path !== "")
            trail.append({kind: BlameTrailPanel.Blame, sha: sha, path: path, previousSha: "", previousPath: "",
                          line: 0, picked: -1})
        scroll = 0
    }
    onShaChanged: restart()
    onPathChanged: restart()
    Component.onCompleted: {
        restart()
        settled = true
    }

    // Goes on from row `row` of panel `from` to a new panel, in place of
    // any the trail had beyond it
    function push(from: int, row: int, step: var) {
        back(from)
        trail.setProperty(from, "picked", row)
        trail.append(Object.assign({previousSha: "", previousPath: "", picked: -1}, step))
        scroll = maxScroll
    }
    // Drops the panels beyond panel `to`
    function back(to: int) {
        if (to < 0 || to >= trail.count - 1)
            return
        trail.remove(to + 1, trail.count - to - 1)
        trail.setProperty(to, "picked", -1)
        scroll = maxScroll
    }

    ListModel {
        id: trail
    }

    Shortcut {
        sequence: "Backspace"
        enabled: view.active && view.visible && trail.count > 1
        onActivated: view.back(trail.count - 2)
    }

    FontMetrics {
        id: metrics
        font: view.monoFont
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            id: strip

            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            Repeater {
                model: trail

                // A panel: the newest at the right, each older one left of it
                Rectangle {
                    id: panel

                    required property int index
                    required property int kind
                    required property string sha
                    required property string path
                    required property string previousSha
                    required property string previousPath
                    required property int line
                    required property int picked

                    readonly property bool isBlame: kind === BlameTrailPanel.Blame

                    objectName: "trailPanel" + index
                    x: view.width - (index + 1 - view.scroll) * view.panelWidth
                    width: view.panelWidth
                    height: strip.height
                    color: Styles.TokenInterface.semantics.background_default

                    BlameTrailPanel {
                        id: content
                        workDir: view.workDir
                        kind: panel.kind
                        sha: panel.sha
                        path: panel.path
                        previousSha: panel.previousSha
                        previousPath: panel.previousPath
                        line: panel.line
                        // To the line the way came for, once laid out
                        onLoaded: Qt.callLater(() => {
                            if (focusRow >= 0)
                                rows.positionViewAtIndex(focusRow, ListView.Center)
                        })
                    }

                    ColumnLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 1
                        spacing: 0

                        Pane {
                            Layout.fillWidth: true
                            padding: 6

                            RowLayout {
                                anchors.fill: parent
                                spacing: 6

                                Icon {
                                    name: panel.isBlame ? "file" : "git-commit-horizontal"
                                    color: Styles.TokenInterface.semantics.text_muted
                                }
                                Label {
                                    text: panel.sha.substring(0, 8)
                                    font.family: view.monoFont.family
                                    font.bold: true
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: panel.isBlame ? qsTr("%1 as of %2").arg(panel.path).arg(content.date)
                                                        : `${content.author} · ${content.date} · ${content.subject}`
                                    textFormat: Text.PlainText
                                    elide: panel.isBlame ? Text.ElideMiddle : Text.ElideRight

                                    HoverHandler {
                                        id: titleHover
                                    }
                                    ToolTip.visible: titleHover.hovered
                                    ToolTip.delay: 500
                                    ToolTip.text: `${panel.sha.substring(0, 10)} · ${content.author} · ${content.date}\n${content.subject}\n${panel.path}`
                                }
                                BusyIndicator {
                                    implicitWidth: 20
                                    implicitHeight: 20
                                    padding: 1
                                    running: content.busy
                                    visible: running
                                }
                                IconButton {
                                    objectName: "trailBack"
                                    visible: panel.index > 0
                                    iconName: "x"
                                    onClicked: view.back(panel.index - 1)
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Close this step and the ones after it")
                                }
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            Layout.margins: 8
                            visible: text !== ""
                            text: content.error !== "" ? content.error
                                  : !content.busy && rows.count === 0 ? qsTr("Nothing changed in this file.") : ""
                            wrapMode: Text.Wrap
                            color: content.error !== "" ? Styles.TokenInterface.semantics.danger_default
                                                        : Styles.TokenInterface.semantics.text_muted
                        }
                        ListView {
                            id: rows

                            objectName: "trailRows"
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            clip: true
                            model: content
                            boundsBehavior: Flickable.StopAtBounds
                            boundsMovement: Flickable.StopAtBounds
                            flickableDirection: Flickable.AutoFlickIfNeeded
                            contentWidth: Math.max(width, 1600)
                            ScrollBar.vertical: ScrollBar {}
                            ScrollBar.horizontal: ScrollBar {}

                            delegate: Rectangle {
                                id: row

                                required property int index
                                required property int kind
                                required property string text
                                required property int oldLine
                                required property int newLine
                                required property string sha
                                required property string shortSha
                                required property string author
                                required property int origLine
                                required property string origPath
                                required property string previousSha
                                required property string previousPath

                                // Where a click leads: a blame's line to
                                // its commit; a line a commit added to the
                                // file as it left it, any other to the
                                // file before it
                                readonly property bool leads: kind === BlameTrailPanel.Line ? sha !== ""
                                    : kind === BlameTrailPanel.Added ? true
                                    : kind !== BlameTrailPanel.Hunk && panel.previousSha !== ""
                                readonly property bool isPicked: panel.picked === index
                                readonly property bool isFocus: content.focusRow === index

                                function follow() {
                                    if (kind === BlameTrailPanel.Line)
                                        view.push(panel.index, index, {kind: BlameTrailPanel.Commit, sha: sha, path: origPath,
                                                                       previousSha: previousSha, previousPath: previousPath,
                                                                       line: origLine})
                                    else if (kind === BlameTrailPanel.Added)
                                        view.push(panel.index, index, {kind: BlameTrailPanel.Blame, sha: panel.sha,
                                                                       path: panel.path, line: newLine})
                                    else
                                        view.push(panel.index, index, {kind: BlameTrailPanel.Blame, sha: panel.previousSha,
                                                                       path: panel.previousPath, line: oldLine})
                                }

                                width: rows.contentWidth
                                height: metrics.height + 4
                                color: isPicked ? Styles.TokenInterface.semantics.selection_default
                                       : kind === BlameTrailPanel.Hunk ? Styles.TokenInterface.semantics.diff_hunk
                                       : kind === BlameTrailPanel.Added ? Styles.TokenInterface.semantics.diff_added
                                       : kind === BlameTrailPanel.Removed ? Styles.TokenInterface.semantics.diff_removed
                                       : isFocus ? Styles.TokenInterface.semantics.diff_changed
                                       : rowHover.hovered && leads ? Qt.alpha(Styles.TokenInterface.semantics.text_muted, 0.12)
                                       : "transparent"

                                HoverHandler {
                                    id: rowHover
                                    cursorShape: row.leads ? Qt.PointingHandCursor : Qt.ArrowCursor
                                }
                                TapHandler {
                                    enabled: row.leads
                                    onTapped: row.follow()
                                }
                                ToolTip.visible: rowHover.hovered && row.leads
                                ToolTip.delay: 800
                                ToolTip.text: row.kind === BlameTrailPanel.Line ? qsTr("Show commit %1, which last changed this line").arg(row.shortSha)
                                              : row.kind === BlameTrailPanel.Added ? qsTr("Blame the file as this commit left it")
                                              : qsTr("Blame the file before this commit, to see who wrote this line")

                                // The line the way came for
                                Rectangle {
                                    visible: row.isFocus
                                    width: 3
                                    height: parent.height
                                    color: Styles.TokenInterface.semantics.warning_default
                                }
                                Row {
                                    anchors.verticalCenter: parent.verticalCenter
                                    leftPadding: 6
                                    spacing: 0

                                    Label {
                                        visible: panel.isBlame
                                        width: 180
                                        text: `${row.shortSha}  ${row.author}`
                                        font.family: view.monoFont.family
                                        font.pointSize: view.monoFont.pointSize - 1
                                        elide: Text.ElideRight
                                        color: rowHover.hovered && row.leads ? Styles.TokenInterface.semantics.text_link
                                                                             : Styles.TokenInterface.semantics.text_default
                                        opacity: rowHover.hovered ? 1 : 0.65
                                    }
                                    Label {
                                        visible: !panel.isBlame && row.kind !== BlameTrailPanel.Hunk
                                        width: 44
                                        rightPadding: 6
                                        horizontalAlignment: Text.AlignRight
                                        text: row.oldLine > 0 ? row.oldLine : ""
                                        font: view.monoFont
                                        color: Styles.TokenInterface.semantics.text_muted
                                    }
                                    Label {
                                        visible: row.kind !== BlameTrailPanel.Hunk
                                        width: 44
                                        rightPadding: 6
                                        horizontalAlignment: Text.AlignRight
                                        text: row.newLine > 0 ? row.newLine : ""
                                        font: view.monoFont
                                        color: Styles.TokenInterface.semantics.text_muted
                                    }
                                    Text {
                                        visible: !panel.isBlame && row.kind !== BlameTrailPanel.Hunk
                                        width: metrics.averageCharacterWidth * 2
                                        text: row.kind === BlameTrailPanel.Added ? "+"
                                              : row.kind === BlameTrailPanel.Removed ? "−" : ""
                                        font: view.monoFont
                                        color: Styles.TokenInterface.semantics.text_muted
                                    }
                                    Text {
                                        text: row.text.replace(/\t/g, "    ")
                                        textFormat: Text.PlainText
                                        font: view.monoFont
                                        color: row.kind === BlameTrailPanel.Hunk ? Styles.TokenInterface.semantics.text_muted
                                                                                 : Styles.TokenInterface.semantics.text_default
                                    }
                                }
                            }
                        }
                    }
                    // Between this panel and the older one left of it
                    Rectangle {
                        width: 1
                        height: parent.height
                        color: Styles.TokenInterface.semantics.stroke_subtle
                    }
                }
            }
        }
        // Along the trail, once it is longer than the view is wide
        ScrollBar {
            readonly property real contentWidth: Math.max(1, trail.count * view.panelWidth)

            Layout.fillWidth: true
            orientation: Qt.Horizontal
            visible: view.maxScroll > 0
            policy: ScrollBar.AlwaysOn
            size: view.width / contentWidth
            position: (contentWidth - view.width) / contentWidth - view.scroll / trail.count
            onPositionChanged: {
                if (pressed)
                    view.scroll = Math.max(0, Math.min(view.maxScroll, trail.count - 2 - position * trail.count))
            }
        }
    }
}
