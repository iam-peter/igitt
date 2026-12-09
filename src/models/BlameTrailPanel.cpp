#include "BlameTrailPanel.h"

#include "core/DiffParser.h"
#include "core/StateLoader.h"

#include <QDateTime>

BlameTrailPanel::BlameTrailPanel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_pool.setMaxThreadCount(1);
}

BlameTrailPanel::~BlameTrailPanel()
{
    m_pool.clear();
    m_pool.waitForDone();
}

BlameTrailPanel::Content BlameTrailPanel::load(const GitRunner &git, Kind kind, const QString &sha, const QString &path,
                                               const QString &previousSha, const QString &previousPath, int line)
{
    Content content;
    const GitResult info = git.run({QStringLiteral("show"), QStringLiteral("-s"),
                                    QStringLiteral("--format=%an%x1f%at%x1f%s"), sha, QStringLiteral("--")});
    const QList<QByteArray> fields = info.out.trimmed().split('\x1f');
    if (info.ok() && fields.size() >= 3) {
        content.author = QString::fromUtf8(fields[0]);
        content.date = QDateTime::fromSecsSinceEpoch(fields[1].toLongLong()).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
        content.subject = QString::fromUtf8(fields.mid(2).join('\x1f'));
    }

    if (kind == Blame) {
        const QList<TimelapseLine> lines = blameFile(git, sha, path, {}, &content.error);
        content.rows.reserve(lines.size());
        for (const TimelapseLine &blamed : lines) {
            Row row;
            row.text = blamed.text;
            row.newLine = blamed.lineNo;
            row.blame = blamed;
            content.rows.append(row);
        }
        if (line >= 1 && line <= lines.size())
            content.focusRow = line - 1;
        return content;
    }

    // Against the file blame looks at next; where the file begins, the
    // commit by itself, which adds it
    const GitResult diff = previousSha.isEmpty()
            ? git.run(QStringList{QStringLiteral("show"), QStringLiteral("--format="),
                                  QStringLiteral("--diff-merges=first-parent")}
                      + diffFormatArgs() + QStringList{sha, QStringLiteral("--"), path})
            : git.run(QStringList{QStringLiteral("diff")} + diffFormatArgs()
                      + QStringList{previousSha + QLatin1Char(':') + previousPath, sha + QLatin1Char(':') + path});
    if (!diff.ok()) {
        content.error = diff.errorText();
        return content;
    }
    const QList<FileDiff> files = parseDiff(diff.out);
    if (files.isEmpty())
        return content;
    for (const DiffHunk &hunk : files.first().hunks) {
        Row header;
        header.kind = Hunk;
        header.text = QString::fromUtf8(hunk.header());
        content.rows.append(header);
        // The line itself, or else the hunk that has its place
        if (content.focusRow < 0 && line >= hunk.newStart && line < hunk.newStart + std::max(1, hunk.newCount))
            content.focusRow = int(content.rows.size()) - 1;
        for (const DiffLine &diffLine : hunk.lines) {
            if (diffLine.kind == DiffLine::NoNewline)
                continue;
            Row row;
            row.kind = diffLine.kind == DiffLine::Added ? Added : diffLine.kind == DiffLine::Removed ? Removed : Context;
            row.text = QString::fromUtf8(diffLine.content);
            row.oldLine = std::max(0, diffLine.oldLine);
            row.newLine = std::max(0, diffLine.newLine);
            if (row.newLine == line && line > 0)
                content.focusRow = int(content.rows.size());
            content.rows.append(row);
        }
    }
    return content;
}

void BlameTrailPanel::componentComplete()
{
    if (m_workDir.isEmpty() || m_sha.isEmpty() || m_path.isEmpty())
        return;
    m_busy = true;
    emit busyChanged();
    m_pool.start([this, git = GitRunner(m_workDir), kind = m_kind, sha = m_sha, path = m_path,
                  previousSha = m_previousSha, previousPath = m_previousPath, line = m_line] {
        Content content = load(git, kind, sha, path, previousSha, previousPath, line);
        QMetaObject::invokeMethod(this, [this, content = std::move(content)] {
            beginResetModel();
            m_rows = content.rows;
            endResetModel();
            m_focusRow = content.focusRow;
            m_author = content.author;
            m_date = content.date;
            m_subject = content.subject;
            m_error = content.error;
            m_busy = false;
            emit busyChanged();
            emit loaded();
        }, Qt::QueuedConnection);
    });
}

int BlameTrailPanel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant BlameTrailPanel::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const Row &row = m_rows[index.row()];
    switch (role) {
    case KindRole: return row.kind;
    case TextRole: return row.text;
    case OldLineRole: return row.oldLine;
    case NewLineRole: return row.newLine;
    case ShaRole: return row.blame.sha;
    case ShortShaRole: return row.blame.sha.left(8);
    case AuthorRole: return row.blame.author;
    case OrigLineRole: return row.blame.origLine;
    case OrigPathRole: return row.blame.origPath;
    case PreviousShaRole: return row.blame.previousSha;
    case PreviousPathRole: return row.blame.previousPath;
    }
    return {};
}

QHash<int, QByteArray> BlameTrailPanel::roleNames() const
{
    return {
        {KindRole, "kind"},
        {TextRole, "text"},
        {OldLineRole, "oldLine"},
        {NewLineRole, "newLine"},
        {ShaRole, "sha"},
        {ShortShaRole, "shortSha"},
        {AuthorRole, "author"},
        {OrigLineRole, "origLine"},
        {OrigPathRole, "origPath"},
        {PreviousShaRole, "previousSha"},
        {PreviousPathRole, "previousPath"},
    };
}
