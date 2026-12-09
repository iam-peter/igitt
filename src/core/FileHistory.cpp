#include "FileHistory.h"

#include "DiffParser.h"
#include "StateLoader.h"
#include "WordDiff.h"

#include <QHash>
#include <QMap>
#include <QRegularExpression>

QList<FileRevision> loadFileRevisions(const GitRunner &git, const QString &path, const QString &head)
{
    const GitResult result = git.run({QStringLiteral("log"), QStringLiteral("--follow"), QStringLiteral("--name-only"),
                                      QStringLiteral("--format=%x01%H%x1f%an%x1f%at%x1f%s"), head,
                                      QStringLiteral("--"), path});
    QList<FileRevision> revisions;
    if (!result.ok())
        return revisions;
    for (const QByteArray &record : result.out.split('\x01')) {
        const QList<QByteArray> lines = record.trimmed().split('\n');
        const QList<QByteArray> fields = lines.first().split('\x1f');
        if (fields.size() < 4)
            continue;
        FileRevision revision;
        revision.sha = QString::fromLatin1(fields[0]);
        revision.author = QString::fromUtf8(fields[1]);
        revision.date = QDateTime::fromSecsSinceEpoch(fields[2].toLongLong());
        revision.subject = QString::fromUtf8(fields.mid(3).join('\x1f'));
        revision.path = QString::fromUtf8(lines.last().trimmed());
        revisions.prepend(revision);
    }
    return revisions;
}

namespace {

// For each pair of a hunk without context, its k-th removed line and its
// k-th added line, whether they are one line edited
QList<bool> editedPairs(const DiffHunk &hunk)
{
    QList<int> removed;
    for (int i = 0; i < hunk.lines.size(); ++i) {
        if (hunk.lines[i].kind == DiffLine::Removed)
            removed.append(i);
    }
    QList<bool> edited(std::min(hunk.oldCount, hunk.newCount), false);
    for (const auto &[from, to] : editedLines(hunk.lines)) {
        const qsizetype k = removed.indexOf(from);
        if (k >= 0 && k < edited.size())
            edited[k] = true;
    }
    return edited;
}

} // namespace

QList<FlowRun> flowRuns(const QList<DiffHunk> &hunks, int oldLines)
{
    QList<FlowRun> runs;
    int oldPos = 0;
    int newPos = 0;
    const auto keep = [&](int until) {
        if (until > oldPos) {
            runs.append({LineChange::Kept, oldPos, until - oldPos, newPos, until - oldPos});
            newPos += until - oldPos;
            oldPos = until;
        }
    };
    for (const DiffHunk &hunk : hunks) {
        // Without context, an empty side's start is the line before it
        const int oldBegin = hunk.oldCount > 0 ? hunk.oldStart - 1 : hunk.oldStart;
        keep(oldBegin);
        // The lines edited flow on as changed; the others are removed and
        // added, each run of them where the edits leave off
        const QList<bool> edited = editedPairs(hunk);
        const int paired = int(edited.size());
        for (int k = 0; k < paired;) {
            int end = k;
            while (end < paired && edited[end] == edited[k])
                ++end;
            const int count = end - k;
            if (edited[k]) {
                runs.append({LineChange::Changed, oldPos + k, count, newPos + k, count});
            } else {
                runs.append({LineChange::Removed, oldPos + k, count, newPos + k, 0});
                runs.append({LineChange::Added, oldPos + end, 0, newPos + k, count});
            }
            k = end;
        }
        if (hunk.oldCount > paired)
            runs.append({LineChange::Removed, oldPos + paired, hunk.oldCount - paired, newPos + paired, 0});
        if (hunk.newCount > paired)
            runs.append({LineChange::Added, oldPos + hunk.oldCount, 0, newPos + paired, hunk.newCount - paired});
        oldPos += hunk.oldCount;
        newPos += hunk.newCount;
    }
    keep(oldLines);
    return runs;
}

namespace {

// The lines of a blob, and whether it looks binary
std::pair<int, bool> countLines(const QByteArray &content)
{
    if (content.contains('\0'))
        return {0, true};
    int lines = int(content.count('\n'));
    if (!content.isEmpty() && !content.endsWith('\n'))
        ++lines;
    return {lines, false};
}

} // namespace

QList<FlowStep> loadFileFlow(const GitRunner &git, const QList<FileRevision> &revisions)
{
    QList<FlowStep> steps;
    for (int i = 0; i < revisions.size(); ++i) {
        const FileRevision &revision = revisions[i];
        const QString blob = revision.sha + QLatin1Char(':') + revision.path;
        FlowStep step;
        if (i == 0) {
            const auto [lines, binary] = countLines(git.run({QStringLiteral("cat-file"), QStringLiteral("-p"), blob}).out);
            step.lines = lines;
            step.added = lines;
            step.binary = binary;
            if (lines > 0)
                step.runs.append({LineChange::Added, 0, 0, 0, lines});
            steps.append(step);
            continue;
        }
        const FileRevision &previous = revisions[i - 1];
        const int before = steps.last().lines;
        const GitResult diff = git.run(QStringList{QStringLiteral("diff"), QStringLiteral("-U0")} + diffFormatArgs()
                                       + QStringList{previous.sha + QLatin1Char(':') + previous.path, blob});
        const QList<FileDiff> files = parseDiff(diff.out);
        if (!files.isEmpty() && files.first().isBinary) {
            // No lines to follow: the whole file is new
            const auto [lines, binary] = countLines(git.run({QStringLiteral("cat-file"), QStringLiteral("-p"), blob}).out);
            step.binary = true;
            step.lines = lines;
            step.removed = before;
            step.added = lines;
            if (before > 0)
                step.runs.append({LineChange::Removed, 0, before, 0, 0});
            if (lines > 0)
                step.runs.append({LineChange::Added, before, 0, 0, lines});
            steps.append(step);
            continue;
        }
        const QList<DiffHunk> hunks = files.isEmpty() ? QList<DiffHunk>() : files.first().hunks;
        step.runs = flowRuns(hunks, before);
        for (const FlowRun &run : std::as_const(step.runs)) {
            switch (run.kind) {
            case LineChange::Kept: break;
            case LineChange::Removed: step.removed += run.oldCount; break;
            case LineChange::Added: step.added += run.newCount; break;
            case LineChange::Changed: step.changed += run.newCount; break;
            }
        }
        step.lines = before + step.added - step.removed;
        steps.append(step);
    }
    return steps;
}

QList<TimelapseLine> blameFile(const GitRunner &git, const QString &sha, const QString &path,
                               const QList<std::pair<int, int>> &ranges, QString *error)
{
    QStringList args{QStringLiteral("blame"), QStringLiteral("--porcelain")};
    for (const auto &[first, last] : ranges)
        args += {QStringLiteral("-L"), QStringLiteral("%1,%2").arg(first).arg(last)};
    const GitResult blame = git.run(args + QStringList{sha, QStringLiteral("--"), path});
    QList<TimelapseLine> lines;
    if (!blame.ok()) {
        if (error)
            *error = blame.errorText();
        return lines;
    }

    // Porcelain: "<sha> <orig> <final> [<count>]", headers the first time a
    // commit appears (its file names again wherever it has several), then
    // the line itself after a tab.
    struct Commit
    {
        QString author;
        QString path;
        QString previousSha;
        QString previousPath;
    };
    static const QRegularExpression header(QStringLiteral("^([0-9a-f]{40,64}) (\\d+) (\\d+)"));
    QHash<QString, Commit> commits;
    QString current;
    int origLine = 0;
    int lineNo = 0;
    for (const QByteArray &raw : blame.out.split('\n')) {
        if (raw.startsWith('\t')) {
            const Commit commit = commits.value(current);
            TimelapseLine line;
            line.text = QString::fromUtf8(raw.mid(1));
            line.lineNo = lineNo;
            line.sha = current;
            line.author = commit.author;
            line.origLine = origLine;
            line.origPath = commit.path;
            line.previousSha = commit.previousSha;
            line.previousPath = commit.previousPath;
            lines.append(line);
            continue;
        }
        if (raw.startsWith("author ")) {
            commits[current].author = QString::fromUtf8(raw.mid(7));
            continue;
        }
        if (raw.startsWith("filename ")) {
            commits[current].path = QString::fromUtf8(raw.mid(9));
            continue;
        }
        if (raw.startsWith("previous ")) {
            const qsizetype space = raw.indexOf(' ', 9);
            commits[current].previousSha = QString::fromLatin1(raw.mid(9, space - 9));
            commits[current].previousPath = QString::fromUtf8(raw.mid(space + 1));
            continue;
        }
        const QRegularExpressionMatch m = header.match(QString::fromLatin1(raw));
        if (m.hasMatch()) {
            current = m.captured(1);
            origLine = m.captured(2).toInt();
            lineNo = m.captured(3).toInt();
        }
    }
    return lines;
}

namespace {

QHash<QString, int> revisionsBySha(const QList<FileRevision> &revisions)
{
    QHash<QString, int> indexBySha;
    for (int i = 0; i < revisions.size(); ++i)
        indexBySha.insert(revisions[i].sha, i);
    return indexBySha;
}

} // namespace

LayerBelow loadLayerBelow(const GitRunner &git, const QList<FileRevision> &revisions, const TimelapseLine &line,
                          QString *error)
{
    LayerBelow layer;
    layer.first = line.origLine;
    layer.count = 1;
    if (line.sha.isEmpty() || line.previousSha.isEmpty())
        return layer; // the file begins there
    const GitResult diff = git.run(QStringList{QStringLiteral("diff"), QStringLiteral("-U0")} + diffFormatArgs()
                                   + QStringList{line.previousSha + QLatin1Char(':') + line.previousPath,
                                                 line.sha + QLatin1Char(':') + line.origPath});
    if (!diff.ok()) {
        if (error)
            *error = diff.errorText();
        return layer;
    }
    const QList<FileDiff> files = parseDiff(diff.out);
    if (files.isEmpty())
        return layer;
    for (const DiffHunk &hunk : files.first().hunks) {
        if (line.origLine < hunk.newStart || line.origLine >= hunk.newStart + hunk.newCount)
            continue;
        layer.first = hunk.newStart;
        layer.count = hunk.newCount;
        if (hunk.oldCount == 0)
            break; // only added
        layer.lines = blameFile(git, line.previousSha, line.previousPath,
                                {{hunk.oldStart, hunk.oldStart + hunk.oldCount - 1}}, error);
        const QHash<QString, int> indexBySha = revisionsBySha(revisions);
        for (TimelapseLine &below : layer.lines)
            below.revision = indexBySha.value(below.sha, -1);
        break;
    }
    return layer;
}

QList<TimelapseLine> loadTimelapse(const GitRunner &git, const QList<FileRevision> &revisions, int index,
                                   bool withDeleted, QString *error, QList<FlowRun> *runs)
{
    if (index < 0 || index >= revisions.size())
        return {};
    const FileRevision &revision = revisions[index];
    const QHash<QString, int> indexBySha = revisionsBySha(revisions);

    QString failure;
    QList<TimelapseLine> lines = blameFile(git, revision.sha, revision.path, {}, &failure);
    if (!failure.isEmpty()) {
        if (error)
            *error = failure;
        return lines;
    }
    for (TimelapseLine &line : lines)
        line.revision = indexBySha.value(line.sha, -1);

    // The first revision adds the whole file
    if (index == 0) {
        for (TimelapseLine &line : lines)
            line.change = LineChange::Added;
        if (runs && !lines.isEmpty())
            *runs = {{LineChange::Added, 0, 0, 0, int(lines.size())}};
        return lines;
    }

    // What this revision did, against the one before it, as in the flow:
    // the lines it added and changed by their line number, the ones it
    // removed by the line they were before.
    const FileRevision &previous = revisions[index - 1];
    const GitResult diff = git.run(QStringList{QStringLiteral("diff"), QStringLiteral("-U0")} + diffFormatArgs()
                                   + QStringList{previous.sha + QLatin1Char(':') + previous.path,
                                                 revision.sha + QLatin1Char(':') + revision.path});
    QHash<int, LineChange> changes;
    QMap<int, QList<TimelapseLine>> deletedBefore;
    const QList<FileDiff> files = parseDiff(diff.out);
    if (runs) {
        const QList<DiffHunk> hunks = files.isEmpty() ? QList<DiffHunk>() : files.first().hunks;
        int before = int(lines.size());
        for (const DiffHunk &hunk : hunks)
            before += hunk.oldCount - hunk.newCount;
        *runs = flowRuns(hunks, before);
    }
    for (const FileDiff &file : files) {
        for (const DiffHunk &hunk : file.hunks) {
            const QList<bool> edited = editedPairs(hunk);
            const int paired = int(edited.size());
            const int first = hunk.newCount == 0 ? hunk.newStart + 1 : hunk.newStart;
            int removed = 0;
            int added = 0;
            for (const DiffLine &line : hunk.lines) {
                if (line.kind == DiffLine::Added) {
                    changes.insert(line.newLine, added < paired && edited[added] ? LineChange::Changed : LineChange::Added);
                    ++added;
                } else if (line.kind == DiffLine::Removed) {
                    if (!(removed < paired && edited[removed])) {
                        TimelapseLine deleted;
                        deleted.change = LineChange::Removed;
                        deleted.text = QString::fromUtf8(line.content);
                        deleted.lineNo = line.oldLine; // for its blame, below
                        deletedBefore[first + std::min(removed, paired)].append(deleted);
                    }
                    ++removed;
                }
            }
        }
    }
    for (TimelapseLine &line : lines)
        line.change = changes.value(line.lineNo, LineChange::Kept);
    if (!withDeleted || deletedBefore.isEmpty())
        return lines;

    // Who had added the lines removed: their blame in the revision before
    QList<std::pair<int, int>> ranges;
    for (const QList<TimelapseLine> &group : std::as_const(deletedBefore)) {
        for (const TimelapseLine &deleted : group) {
            if (!ranges.isEmpty() && ranges.last().second + 1 == deleted.lineNo)
                ++ranges.last().second;
            else
                ranges.append({deleted.lineNo, deleted.lineNo});
        }
    }
    QHash<int, TimelapseLine> origins;
    for (const TimelapseLine &origin : blameFile(git, previous.sha, previous.path, ranges))
        origins.insert(origin.lineNo, origin);

    QList<TimelapseLine> merged;
    merged.reserve(lines.size() + deletedBefore.size());
    const auto addDeleted = [&](int position) {
        for (const TimelapseLine &deleted : deletedBefore.value(position)) {
            // Unknown, should the blame have failed
            TimelapseLine line = origins.value(deleted.lineNo);
            line.revision = line.sha.isEmpty() ? -1 : indexBySha.value(line.sha, -1);
            line.change = LineChange::Removed;
            line.text = deleted.text;
            line.lineNo = 0;
            merged.append(line);
        }
    };
    for (const TimelapseLine &line : std::as_const(lines)) {
        addDeleted(line.lineNo);
        merged.append(line);
    }
    addDeleted(int(lines.size()) + 1);
    return merged;
}

qreal mapLine(const QList<FlowRun> &runs, qreal line, bool forward)
{
    qreal end = 0;
    for (const FlowRun &run : runs) {
        const int from = forward ? run.oldStart : run.newStart;
        const int count = forward ? run.oldCount : run.newCount;
        const int to = forward ? run.newStart : run.oldStart;
        const int toCount = forward ? run.newCount : run.oldCount;
        end = std::max<qreal>(end, to + toCount);
        if (count == 0 || line < from || line >= from + count)
            continue;
        // Kept and changed lines keep their place in the run; the others
        // are where they went or came from
        return toCount == count ? to + (line - from) : to;
    }
    return end; // past the end of the file
}
