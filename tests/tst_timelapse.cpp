#include "core/FileHistory.h"
#include "models/BlameTrailPanel.h"
#include "models/Timelapse.h"

#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace Qt::StringLiterals;

class TestTimelapse : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        qputenv("GIT_CONFIG_GLOBAL", "/dev/null");
        qputenv("GIT_CONFIG_NOSYSTEM", "1");
        qputenv("GIT_COMMITTER_NAME", "Test");
        qputenv("GIT_COMMITTER_EMAIL", "test@example.com");
        QVERIFY(m_dir.isValid());
        m_git.setWorkDir(m_dir.path());
        git({"init", "-q", "-b", "main"});

        // r0 creates the file, r1 edits a line, replaces one and adds one,
        // r2 renames it and deletes the first line.
        write("f.txt", "alpha\nbeta\ngamma\ndelta\nepsilon\n");
        commit("Create", "Ann");
        write("f.txt", "alpha\nbeta 2\ngamma\nDELTA\nepsilon\nzeta\n");
        commit("Change beta", "Bob");
        QFile::remove(m_dir.filePath("f.txt"));
        write("g.txt", "beta 2\ngamma\nDELTA\nepsilon\nzeta\n");
        commit("Rename and drop alpha", "Cid");
    }

    void followsRenames()
    {
        const QList<FileRevision> revisions = loadFileRevisions(m_git, u"g.txt"_s);
        QCOMPARE(revisions.size(), 3);
        QCOMPARE(revisions[0].subject, u"Create"_s);
        QCOMPARE(revisions[0].path, u"f.txt"_s);
        QCOMPARE(revisions[2].path, u"g.txt"_s);
        QCOMPARE(revisions[1].author, u"Bob"_s);
    }

    void blamesEachLineToItsRevision()
    {
        const QList<FileRevision> revisions = loadFileRevisions(m_git, u"g.txt"_s);
        const QList<TimelapseLine> lines = loadTimelapse(m_git, revisions, 1, false);
        QCOMPARE(lines.size(), 6);
        QCOMPARE(lines[0].text, u"alpha"_s);
        QCOMPARE(lines[0].revision, 0);
        QCOMPARE(lines[0].change, LineChange::Kept);
        QCOMPARE(lines[1].text, u"beta 2"_s);
        QCOMPARE(lines[1].revision, 1);
        QCOMPARE(lines[1].author, u"Bob"_s);
        // Edited, as the diff view would mark its words
        QCOMPARE(lines[1].change, LineChange::Changed);
        // Nothing in common with delta: added in its place
        QCOMPARE(lines[3].change, LineChange::Added);
        QCOMPARE(lines[5].change, LineChange::Added); // zeta
    }

    void showsDeletedLinesWhereTheyWere()
    {
        const QList<FileRevision> revisions = loadFileRevisions(m_git, u"g.txt"_s);
        QList<TimelapseLine> lines = loadTimelapse(m_git, revisions, 1, true);
        QCOMPARE(lines.size(), 7);
        QCOMPARE(lines[3].change, LineChange::Removed);
        QCOMPARE(lines[3].text, u"delta"_s);
        QCOMPARE(lines[4].text, u"DELTA"_s);
        // Blamed to the revision that had added it, not the one removing it
        QCOMPARE(lines[3].revision, 0);
        QCOMPARE(lines[3].author, u"Ann"_s);
        QCOMPARE(lines[3].sha, revisions[0].sha);
        QCOMPARE(lines[3].origLine, 4);
        // The line edited is shown once, as changed
        QVERIFY(std::none_of(lines.cbegin(), lines.cend(), [](const TimelapseLine &l) { return l.text == "beta"_L1; }));

        // Across the rename too; nothing in it was changed, only removed.
        lines = loadTimelapse(m_git, revisions, 2, true);
        QCOMPARE(lines.first().change, LineChange::Removed);
        QCOMPARE(lines.first().text, u"alpha"_s);
        QCOMPARE(lines.first().revision, 0);
        QCOMPARE(lines.first().origPath, u"f.txt"_s);
        QCOMPARE(lines[1].revision, 1);
        QVERIFY(std::all_of(lines.cbegin() + 1, lines.cend(),
                            [](const TimelapseLine &l) { return l.change == LineChange::Kept; }));
    }

    // Below a line is what its commit replaced there, blamed in turn, down
    // to where the file begins.
    void findsTheLayerBelowALine()
    {
        const QList<FileRevision> revisions = loadFileRevisions(m_git, u"g.txt"_s);
        const QList<TimelapseLine> lines = loadTimelapse(m_git, revisions, 2, false);
        QCOMPARE(lines[0].text, u"beta 2"_s);
        QCOMPARE(lines[0].origLine, 2);
        QCOMPARE(lines[0].origPath, u"f.txt"_s);
        QCOMPARE(lines[0].previousSha, revisions[0].sha);
        LayerBelow below = loadLayerBelow(m_git, revisions, lines[0]);
        QCOMPARE(below.first, 2);
        QCOMPARE(below.count, 1);
        QCOMPARE(below.lines.size(), 1);
        QCOMPARE(below.lines[0].text, u"beta"_s);
        QCOMPARE(below.lines[0].author, u"Ann"_s);
        QCOMPARE(below.lines[0].revision, 0);
        // The file begins there
        QVERIFY(below.lines[0].previousSha.isEmpty());
        QVERIFY(loadLayerBelow(m_git, revisions, below.lines[0]).lines.isEmpty());
        // zeta was only added
        QCOMPARE(lines[4].text, u"zeta"_s);
        below = loadLayerBelow(m_git, revisions, lines[4]);
        QVERIFY(below.lines.isEmpty());
        QCOMPARE(below.first, 6);
    }

    // Each revision's lines against the one before: kept or changed from
    // their old place to their new one, removed, added; the rename does
    // not break it.
    void followsTheFlowOfLines()
    {
        const QList<FileRevision> revisions = loadFileRevisions(m_git, u"g.txt"_s);
        const QList<FlowStep> steps = loadFileFlow(m_git, revisions);
        QCOMPARE(steps.size(), 3);
        const auto runs = [](const FlowStep &step) {
            QStringList list;
            for (const FlowRun &run : step.runs)
                list.append(u"%1 %2+%3 %4+%5"_s.arg(QStringList{u"kept"_s, u"removed"_s, u"added"_s, u"changed"_s}[int(run.kind)])
                                .arg(run.oldStart).arg(run.oldCount).arg(run.newStart).arg(run.newCount));
            return list;
        };
        QCOMPARE(steps[0].lines, 5);
        QCOMPARE(runs(steps[0]), QStringList{u"added 0+0 0+5"_s});
        // beta edited, delta replaced by DELTA, zeta came at the end
        QCOMPARE(steps[1].lines, 6);
        QCOMPARE(steps[1].added, 2);
        QCOMPARE(steps[1].changed, 1);
        QCOMPARE(steps[1].removed, 1);
        QCOMPARE(runs(steps[1]), (QStringList{u"kept 0+1 0+1"_s, u"changed 1+1 1+1"_s, u"kept 2+1 2+1"_s,
                                              u"removed 3+1 3+0"_s, u"added 4+0 3+1"_s, u"kept 4+1 4+1"_s,
                                              u"added 5+0 5+1"_s}));
        // Renamed, and alpha dropped
        QCOMPARE(steps[2].lines, 5);
        QCOMPARE(runs(steps[2]), (QStringList{u"removed 0+1 0+0"_s, u"kept 1+5 0+5"_s}));
    }

    // A line found again in the next revision and the one before: kept
    // and changed lines where they went, removed and added ones where
    // they went or came from; what a revision is shown with matches its
    // flow.
    void mapsLinesBetweenRevisions()
    {
        const QList<FileRevision> revisions = loadFileRevisions(m_git, u"g.txt"_s);
        QCOMPARE(revisions.size(), 3);
        const QList<FlowStep> steps = loadFileFlow(m_git, revisions);
        // beta edited, delta replaced by DELTA, zeta came at the end
        const QList<FlowRun> &runs = steps[1].runs;
        QCOMPARE(mapLine(runs, 0.5, true), 0.5);  // alpha, kept
        QCOMPARE(mapLine(runs, 1, true), 1.0);    // beta, changed
        QCOMPARE(mapLine(runs, 3, true), 3.0);    // delta, removed where DELTA came
        QCOMPARE(mapLine(runs, 4.25, true), 4.25); // epsilon
        QCOMPARE(mapLine(runs, 5, false), 5.0);   // zeta, added after epsilon
        QCOMPARE(mapLine(runs, 3, false), 4.0);   // DELTA, added where delta was
        // Renamed, and alpha dropped: every line one up
        QCOMPARE(mapLine(steps[2].runs, 3, true), 2.0);
        QCOMPARE(mapLine(steps[2].runs, 0, true), 0.0);

        QList<FlowRun> shown;
        loadTimelapse(m_git, revisions, 1, true, nullptr, &shown);
        QCOMPARE(shown.size(), runs.size());
        for (int i = 0; i < runs.size(); ++i) {
            QCOMPARE(int(shown[i].kind), int(runs[i].kind));
            QCOMPARE(shown[i].oldStart, runs[i].oldStart);
            QCOMPARE(shown[i].newStart, runs[i].newStart);
        }
    }

    // In one hunk, the lines paired as edits flow on as changed, the
    // others are removed and added where they are, the rest added after.
    void splitsAHunkIntoEditsAndReplacements()
    {
        DiffHunk hunk;
        hunk.oldStart = 2;
        hunk.oldCount = 3;
        hunk.newStart = 2;
        hunk.newCount = 4;
        for (const char *line : {"int a = 1;", "foo", "return x;"})
            hunk.lines.append({DiffLine::Removed, line});
        for (const char *line : {"int a = 2;", "bar", "return y;", "extra"})
            hunk.lines.append({DiffLine::Added, line});
        QStringList list;
        for (const FlowRun &run : flowRuns({hunk}, 5))
            list.append(u"%1 %2+%3 %4+%5"_s.arg(QStringList{u"kept"_s, u"removed"_s, u"added"_s, u"changed"_s}[int(run.kind)])
                            .arg(run.oldStart).arg(run.oldCount).arg(run.newStart).arg(run.newCount));
        QCOMPARE(list, (QStringList{u"kept 0+1 0+1"_s, u"changed 1+1 1+1"_s, u"removed 2+1 2+0"_s, u"added 3+0 2+1"_s,
                                    u"changed 3+1 3+1"_s, u"added 4+0 4+1"_s, u"kept 4+1 5+1"_s}));
    }

    void modelLoadsInTheBackground()
    {
        Timelapse lapse;
        lapse.setWorkDir(m_dir.path());
        lapse.setPath(u"g.txt"_s);
        QTRY_COMPARE(lapse.revisionCount(), 3);
        QCOMPARE(lapse.revision(), 2); // the newest
        QTRY_VERIFY(!lapse.busy() && lapse.rowCount() == 6); // alpha deleted, 5 lines
        // Rows and lines: the deleted row is at the line it was before
        const int kept = int(LineChange::Kept);
        const int removed = int(LineChange::Removed);
        const int added = int(LineChange::Added);
        const int changed = int(LineChange::Changed);
        QCOMPARE(lapse.changes(), (QList<int>{removed, kept, kept, kept, kept, kept}));
        QVERIFY(lapse.hiddenRemovals().isEmpty());
        QCOMPARE(lapse.lineAt(0.5), 0.0);
        QCOMPARE(lapse.lineAt(1.5), 0.5);
        QCOMPARE(lapse.lineAt(6), 5.0);
        QCOMPARE(lapse.rowOf(0), 1.0);
        QCOMPARE(lapse.rowOf(2.5), 3.5);
        // Hidden, the deleted lines are marked where they were, without
        // reading the file again
        lapse.setShowDeleted(false);
        QVERIFY(!lapse.busy());
        QCOMPARE(lapse.rowCount(), 5);
        QCOMPARE(lapse.changes(), (QList<int>{kept, kept, kept, kept, kept}));
        QCOMPARE(lapse.hiddenRemovals(), QList<int>{0});
        QCOMPARE(lapse.rowOf(2.5), 2.5);
        lapse.setShowDeleted(true);
        QCOMPARE(lapse.rowCount(), 6);

        // beta edited, delta replaced by DELTA, zeta added
        lapse.setRevision(1);
        QTRY_VERIFY(!lapse.busy() && lapse.rowCount() == 7);
        QCOMPARE(lapse.changes(), (QList<int>{kept, changed, kept, removed, added, kept, added}));
        QCOMPARE(lapse.rowOf(3), 4.0);
        lapse.setShowDeleted(false);
        QCOMPARE(lapse.changes(), (QList<int>{kept, changed, kept, added, kept, added}));
        QCOMPARE(lapse.hiddenRemovals(), QList<int>{3});

        // The hidden lines leave a seam before DELTA, opened by itself
        QCOMPARE(lapse.data(lapse.index(3), Timelapse::SeamRole).toInt(), 1);
        lapse.toggleSeam(3);
        QCOMPARE(lapse.rowCount(), 7);
        QCOMPARE(lapse.data(lapse.index(3), Timelapse::TextRole).toString(), u"delta"_s);
        QVERIFY(lapse.data(lapse.index(3), Timelapse::OpenSeamRole).toBool());
        QCOMPARE(lapse.data(lapse.index(3), Timelapse::RevisionRole).toInt(), 0);
        QCOMPARE(lapse.data(lapse.index(4), Timelapse::SeamRole).toInt(), 0);
        QVERIFY(lapse.hiddenRemovals().isEmpty());
        QCOMPARE(lapse.rowOf(3), 4.0);
        lapse.toggleSeam(3);
        QCOMPARE(lapse.rowCount(), 6);
        QCOMPARE(lapse.hiddenRemovals(), QList<int>{3});

        // Peeled, beta 2 shows the line it replaced above it, which is
        // where the file begins
        QVERIFY(!lapse.data(lapse.index(1), Timelapse::BottomRole).toBool());
        lapse.peel(1);
        QTRY_VERIFY(!lapse.busy() && lapse.rowCount() == 7);
        QCOMPARE(lapse.data(lapse.index(1), Timelapse::TextRole).toString(), u"beta"_s);
        QCOMPARE(lapse.data(lapse.index(1), Timelapse::DepthRole).toInt(), 1);
        QCOMPARE(lapse.data(lapse.index(1), Timelapse::AuthorRole).toString(), u"Ann"_s);
        QVERIFY(lapse.data(lapse.index(1), Timelapse::BottomRole).toBool());
        QVERIFY(lapse.data(lapse.index(2), Timelapse::PeeledRole).toBool());
        QCOMPARE(lapse.changes(), (QList<int>{kept, kept, changed, kept, added, kept, added}));
        QCOMPARE(lapse.rowOf(1), 2.0);
        QCOMPARE(lapse.hiddenRemovals(), QList<int>{4});
        lapse.peel(2);
        QCOMPARE(lapse.rowCount(), 6);
        QVERIFY(!lapse.data(lapse.index(1), Timelapse::PeeledRole).toBool());
        // Nothing below a line only added
        lapse.peel(5);
        QTRY_VERIFY(!lapse.busy() && lapse.data(lapse.index(5), Timelapse::BottomRole).toBool());
        QCOMPARE(lapse.rowCount(), 6);
        lapse.setShowDeleted(true);

        lapse.setRevision(0);
        QTRY_VERIFY(!lapse.busy() && lapse.rowCount() == 5);
        QCOMPARE(lapse.data(lapse.index(0), Timelapse::AgeRole).toReal(), 0.0);
        QCOMPARE(lapse.data(lapse.index(0), Timelapse::ChangeRole).toInt(), int(LineChange::Added));

        // Every revision shown: a line of one found in another, step by
        // step, through the revision that dropped alpha
        QCOMPARE(lapse.mapLine(1, 2, 3), 2.0);
        QCOMPARE(lapse.mapLine(2, 1, 2), 3.0);
        QCOMPARE(lapse.mapLine(0, 2, 3), 2.0); // delta, then DELTA in its place

        lapse.setPath(u"missing.txt"_s);
        QTRY_VERIFY(!lapse.error().isEmpty());
        QCOMPARE(lapse.revisionCount(), 0);
    }

    // The way back from a line: its commit, as a change to the file blame
    // looks at next, and from a line that commit removed, the blame of
    // that file.
    void followsABlameBackPanelByPanel()
    {
        const QList<FileRevision> revisions = loadFileRevisions(m_git, u"g.txt"_s);
        const auto load = [this](BlameTrailPanel &panel, BlameTrailPanel::Kind kind, const QString &sha,
                                 const QString &path, int line) {
            panel.setProperty("workDir", m_dir.path());
            panel.setProperty("kind", kind);
            panel.setProperty("sha", sha);
            panel.setProperty("path", path);
            panel.setProperty("line", line);
            panel.componentComplete();
        };
        const auto text = [](const BlameTrailPanel &panel, int row, int role = BlameTrailPanel::TextRole) {
            return panel.data(panel.index(row), role);
        };

        BlameTrailPanel blame;
        load(blame, BlameTrailPanel::Blame, revisions[2].sha, u"g.txt"_s, 3);
        QTRY_VERIFY(!blame.busy() && blame.rowCount() == 5);
        QCOMPARE(blame.focusRow(), 2);
        QCOMPARE(blame.subject(), u"Rename and drop alpha"_s);
        QCOMPARE(text(blame, 2).toString(), u"DELTA"_s);
        QCOMPARE(text(blame, 2, BlameTrailPanel::ShaRole).toString(), revisions[1].sha);
        QCOMPARE(text(blame, 2, BlameTrailPanel::OrigLineRole).toInt(), 4);
        QCOMPARE(text(blame, 2, BlameTrailPanel::OrigPathRole).toString(), u"f.txt"_s);
        QCOMPARE(text(blame, 2, BlameTrailPanel::PreviousShaRole).toString(), revisions[0].sha);

        // Its commit, at the line: delta went, DELTA came
        BlameTrailPanel commit;
        commit.setProperty("previousSha", revisions[0].sha);
        commit.setProperty("previousPath", u"f.txt"_s);
        load(commit, BlameTrailPanel::Commit, revisions[1].sha, u"f.txt"_s, 4);
        QTRY_VERIFY(!commit.busy() && commit.rowCount() > 0);
        QCOMPARE(commit.author(), u"Bob"_s);
        QCOMPARE(text(commit, 0, BlameTrailPanel::KindRole).toInt(), int(BlameTrailPanel::Hunk));
        const int focus = commit.focusRow();
        QCOMPARE(text(commit, focus).toString(), u"DELTA"_s);
        QCOMPARE(text(commit, focus, BlameTrailPanel::KindRole).toInt(), int(BlameTrailPanel::Added));
        int removed = -1;
        for (int row = 0; row < commit.rowCount(); ++row) {
            if (text(commit, row).toString() == "delta"_L1)
                removed = row;
        }
        QVERIFY(removed >= 0);
        QCOMPARE(text(commit, removed, BlameTrailPanel::KindRole).toInt(), int(BlameTrailPanel::Removed));
        QCOMPARE(text(commit, removed, BlameTrailPanel::OldLineRole).toInt(), 4);

        // The line it removed, in the file before: Ann's, where it begins
        BlameTrailPanel before;
        load(before, BlameTrailPanel::Blame, revisions[0].sha, u"f.txt"_s, 4);
        QTRY_VERIFY(!before.busy() && before.rowCount() == 5);
        QCOMPARE(text(before, before.focusRow()).toString(), u"delta"_s);
        QCOMPARE(text(before, 3, BlameTrailPanel::AuthorRole).toString(), u"Ann"_s);
        QVERIFY(text(before, 3, BlameTrailPanel::PreviousShaRole).toString().isEmpty());

        // Where the file begins, the commit adds all of it
        BlameTrailPanel first;
        load(first, BlameTrailPanel::Commit, revisions[0].sha, u"f.txt"_s, 4);
        QTRY_VERIFY(!first.busy() && first.rowCount() == 6);
        QCOMPARE(text(first, first.focusRow()).toString(), u"delta"_s);
    }

private:
    QByteArray git(const QStringList &args) { return m_git.run(args).out; }

    void write(const QString &name, const QByteArray &content)
    {
        QFile file(m_dir.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(content);
    }

    void commit(const QString &message, const QString &author)
    {
        QProcessEnvironment env;
        env.insert(u"GIT_AUTHOR_NAME"_s, author);
        env.insert(u"GIT_AUTHOR_EMAIL"_s, author.toLower() + u"@example.com"_s);
        git({"add", "-A"});
        m_git.run({"commit", "-q", "-m", message}, {}, env);
    }

    QTemporaryDir m_dir;
    GitRunner m_git;
};

QTEST_GUILESS_MAIN(TestTimelapse)
#include "tst_timelapse.moc"
