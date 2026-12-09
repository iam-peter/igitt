#pragma once

#include "DiffParser.h"
#include "GitRunner.h"

#include <QDateTime>
#include <QList>
#include <QString>

#include <utility>

// One revision of a file, as `git log --follow` lists it.
struct FileRevision
{
    QString sha;
    QString path; // the file's name in this revision
    QString author;
    QDateTime date;
    QString subject;
};

// What a revision did to a line. A removed and an added line that pair up
// as an edit (editedLines(), the lines the diff view marks words in) are
// one line changed; the others are removed or added.
enum class LineChange { Kept, Removed, Added, Changed };

// A line of a file at some revision, for the time-lapse view.
struct TimelapseLine
{
    LineChange change = LineChange::Kept; // by the revision on display; Removed: not in the file
    QString text;
    int lineNo = 0;      // not for Removed
    int revision = -1;   // index into the revisions the line was last changed in; -1 if unknown
    QString sha;         // that commit; of a Removed line, the one that had added it
    QString author;
    // Where blame goes on from there: the line as that commit has it, in
    // the file as it is named there, and the commit and the name blame
    // looks at next, both empty where the file begins
    int origLine = 0;
    QString origPath;
    QString previousSha;
    QString previousPath;
};

// What a commit covered: the lines that were in the place of some of its
// own, blamed in the commit before it.
struct LayerBelow
{
    // The lines of the commit that came in that place, 1-based
    int first = 0;
    int count = 0;
    // The lines they replaced; none where the commit only added
    QList<TimelapseLine> lines;
};

// How the lines of a file go from one revision to the next: a run of
// lines kept or changed, moving from their old place to their new one,
// removed (from their old place, gone at `newStart` of the next revision)
// or added (at their new place, coming in at `oldStart` of the one
// before). Places are 0-based line numbers; a run that is not in a file
// has its count 0 there.
struct FlowRun
{
    LineChange kind = LineChange::Kept;
    int oldStart = 0;
    int oldCount = 0;
    int newStart = 0;
    int newCount = 0;
};

// A revision of a file in its flow: how long the file is then, how many
// lines the revision added, changed and removed, and the runs from the
// revision before. The first revision has its whole file added.
struct FlowStep
{
    int lines = 0;
    int added = 0;
    int changed = 0;
    int removed = 0;
    bool binary = false;
    QList<FlowRun> runs;
};

// The runs a diff without context (-U0) makes of a file of `oldLines`
// lines, in their order in the file.
QList<FlowRun> flowRuns(const QList<DiffHunk> &hunks, int oldLines);

// The flow of a file through `revisions` (as loadFileRevisions() gives
// them), one step for each: each revision against the one before it,
// whatever lies between them in the graph.
QList<FlowStep> loadFileFlow(const GitRunner &git, const QList<FileRevision> &revisions);

// The revisions of `path` reachable from `head`, oldest first, following
// renames.
QList<FileRevision> loadFileRevisions(const GitRunner &git, const QString &path,
                                      const QString &head = QStringLiteral("HEAD"));

// The file at `revisions[index]`, each line blamed to the revision that
// last changed it and marked with what that revision did to it, against
// the one before it as in the flow. With `withDeleted`, the lines it
// removed are listed where they used to be, each blamed to the revision
// that had added it. `runs` gets how the lines go
// from the revision before, as in the flow.
QList<TimelapseLine> loadTimelapse(const GitRunner &git, const QList<FileRevision> &revisions, int index,
                                   bool withDeleted, QString *error = nullptr, QList<FlowRun> *runs = nullptr);

// `path` as `sha` has it, each line with the commit that last changed it
// (revision left unknown), or only the lines of `ranges`, each a first and
// a last line, 1-based.
QList<TimelapseLine> blameFile(const GitRunner &git, const QString &sha, const QString &path,
                               const QList<std::pair<int, int>> &ranges = {}, QString *error = nullptr);

// What the commit of `line` (as blameFile() gives it) replaced where that
// line is: the change it made there to the file blame looks at next, and
// the lines that change took out, blamed in turn, their revisions as in
// `revisions` where they are among them.
LayerBelow loadLayerBelow(const GitRunner &git, const QList<FileRevision> &revisions, const TimelapseLine &line,
                          QString *error = nullptr);

// Where a line (0-based, fractional within it) of one revision is in the
// next, by the runs between them (`forward`), or in the one before: a
// line removed or added is at the place it went or came from.
qreal mapLine(const QList<FlowRun> &runs, qreal line, bool forward);
