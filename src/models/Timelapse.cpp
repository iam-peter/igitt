#include "Timelapse.h"

#include <QVariantMap>

#include <algorithm>

Timelapse::Timelapse(QObject *parent)
    : QAbstractListModel(parent)
{
    m_pool.setMaxThreadCount(1);
}

Timelapse::~Timelapse()
{
    m_pool.clear();
    m_pool.waitForDone();
}

template <typename Result>
void Timelapse::run(std::function<Result()> job, std::function<void(Result)> done)
{
    if (m_pending++ == 0)
        emit busyChanged();
    m_pool.start([this, job, done] {
        Result result = job();
        QMetaObject::invokeMethod(this, [this, done, result = std::move(result)] {
            done(result);
            if (--m_pending == 0)
                emit busyChanged();
        }, Qt::QueuedConnection);
    });
}

void Timelapse::setWorkDir(const QString &dir)
{
    if (m_workDir == dir)
        return;
    m_workDir = dir;
    emit sourceChanged();
    loadRevisions();
}

void Timelapse::setPath(const QString &path)
{
    if (m_path == path)
        return;
    m_path = path;
    emit sourceChanged();
    loadRevisions();
}

void Timelapse::setRevision(int revision)
{
    revision = std::clamp(revision, 0, std::max(0, revisionCount() - 1));
    if (m_revision == revision || m_revisions.isEmpty())
        return;
    m_revision = revision;
    emit revisionChanged();
    loadLines();
}

void Timelapse::setShowDeleted(bool show)
{
    if (m_showDeleted == show)
        return;
    m_showDeleted = show;
    emit showDeletedChanged();
    showLines();
}

void Timelapse::setError(const QString &error)
{
    if (m_error != error) {
        m_error = error;
        emit errorChanged();
    }
}

void Timelapse::loadRevisions()
{
    if (m_workDir.isEmpty() || m_path.isEmpty())
        return;
    const int generation = ++m_generation;
    run<QList<FileRevision>>([git = GitRunner(m_workDir), path = m_path] { return loadFileRevisions(git, path); },
                             [this, generation](const QList<FileRevision> &revisions) {
        if (generation != m_generation)
            return;
        m_revisions = revisions;
        m_stepRuns.clear();
        m_flow.clear();
        ++m_flowGeneration;
        emit flowChanged();
        if (m_flowWanted)
            loadFlow();
        m_revision = -1;
        emit revisionsChanged();
        if (revisions.isEmpty()) {
            setError(tr("%1 has no committed history.").arg(m_path));
            m_allLines.clear();
            showLines();
            return;
        }
        setError({});
        setRevision(int(revisions.size()) - 1);
    });
}

void Timelapse::loadLines()
{
    if (m_revision < 0 || m_revision >= m_revisions.size())
        return;
    const int generation = ++m_generation;
    struct Lines
    {
        QList<TimelapseLine> lines;
        QList<FlowRun> runs;
        QString error;
    };
    // With the deleted lines always, which showLines() leaves out when
    // hidden, still marking where they were
    run<Lines>([git = GitRunner(m_workDir), revisions = m_revisions, index = m_revision] {
        Lines result;
        result.lines = loadTimelapse(git, revisions, index, true, &result.error, &result.runs);
        return result;
    }, [this, generation, index = m_revision](const Lines &result) {
        if (generation != m_generation)
            return;
        if (result.error.isEmpty())
            m_stepRuns.insert(index, result.runs);
        m_allLines = result.lines;
        showLines();
        setError(result.error);
    });
}

void Timelapse::showLines()
{
    beginResetModel();
    m_lines.clear();
    m_blocks.clear();
    QList<TimelapseLine> hidden;
    for (const TimelapseLine &l : std::as_const(m_allLines)) {
        const bool removed = l.change == LineChange::Removed;
        if (removed && !m_showDeleted) {
            hidden.append(l);
            continue;
        }
        Row row;
        static_cast<TimelapseLine &>(row) = l;
        row.id = m_nextId++;
        row.depth = removed ? 1 : 0;
        if (!removed)
            row.hidden.swap(hidden);
        m_lines.append(row);
    }
    m_hiddenAtEnd = hidden;
    reindex();
    endResetModel();
    emit changesChanged();
}

// The rows as the minimap and the scrolling have them
void Timelapse::reindex()
{
    m_changes.clear();
    m_hiddenRemovals.clear();
    m_lineOfRow.clear();
    int line = 0;
    for (const Row &row : std::as_const(m_lines)) {
        if (!row.hidden.isEmpty())
            m_hiddenRemovals.append(int(m_changes.size()));
        m_changes.append(int(row.change));
        m_lineOfRow.append(line);
        if (row.depth == 0)
            ++line;
    }
    if (!m_hiddenAtEnd.isEmpty())
        m_hiddenRemovals.append(int(m_lines.size()));
}

const Timelapse::Block *Timelapse::blockOf(const Row &row) const
{
    for (const Block &block : m_blocks) {
        if (!block.seam && block.parent == row.block && block.sha == row.sha && block.path == row.origPath
            && row.origLine >= block.first && row.origLine < block.first + block.count)
            return &block;
    }
    return nullptr;
}

bool Timelapse::isWithin(int block, int ancestor) const
{
    while (block != 0) {
        if (block == ancestor)
            return true;
        const auto it = std::find_if(m_blocks.cbegin(), m_blocks.cend(), [block](const Block &b) { return b.id == block; });
        if (it == m_blocks.cend())
            return false;
        block = it->parent;
    }
    return false;
}

// Its rows are one run: a layer is shown above its lines, and the layers
// below it within
void Timelapse::removeBlock(int id)
{
    int first = -1;
    int last = -1;
    for (int i = 0; i < m_lines.size(); ++i) {
        if (isWithin(m_lines[i].block, id)) {
            if (first < 0)
                first = i;
            last = i;
        }
    }
    if (first >= 0) {
        beginRemoveRows({}, first, last);
        m_lines.remove(first, last - first + 1);
        endRemoveRows();
    }
    QList<int> gone;
    for (const Block &block : std::as_const(m_blocks)) {
        if (isWithin(block.id, id))
            gone.append(block.id);
    }
    m_blocks.removeIf([&gone](const Block &block) { return gone.contains(block.id); });
}

void Timelapse::insertRows(int at, const QList<TimelapseLine> &lines, int depth, int block)
{
    beginInsertRows({}, at, at + int(lines.size()) - 1);
    for (int i = 0; i < lines.size(); ++i) {
        Row row;
        static_cast<TimelapseLine &>(row) = lines[i];
        row.lineNo = 0;
        row.id = m_nextId++;
        row.depth = depth;
        row.block = block;
        m_lines.insert(at + i, row);
    }
    endInsertRows();
}

void Timelapse::toggleSeam(int row)
{
    if (row < 0 || row > m_lines.size())
        return;
    // One of its lines: hidden again, before the row after them
    if (row < m_lines.size() && m_lines[row].block != 0) {
        const auto it = std::find_if(m_blocks.cbegin(), m_blocks.cend(),
                                     [&](const Block &b) { return b.seam && isWithin(m_lines[row].block, b.id); });
        if (it == m_blocks.cend())
            return;
        const int id = it->id;
        QList<TimelapseLine> hidden;
        int after = -1;
        for (int i = 0; i < m_lines.size(); ++i) {
            if (m_lines[i].block == id) {
                hidden.append(m_lines[i]);
                after = i + 1;
            }
        }
        while (after < m_lines.size() && m_lines[after].block != 0)
            ++after;
        const int rowId = after < m_lines.size() ? m_lines[after].id : 0;
        removeBlock(id);
        for (TimelapseLine &line : hidden)
            line.change = LineChange::Removed;
        if (rowId == 0) {
            m_hiddenAtEnd = hidden;
        } else {
            const auto next = std::find_if(m_lines.begin(), m_lines.end(), [rowId](const Row &r) { return r.id == rowId; });
            next->hidden = hidden;
        }
    } else {
        QList<TimelapseLine> &hidden = row < m_lines.size() ? m_lines[row].hidden : m_hiddenAtEnd;
        if (hidden.isEmpty())
            return;
        const QList<TimelapseLine> lines = hidden;
        hidden.clear();
        Block block;
        block.id = m_nextId++;
        block.seam = true;
        m_blocks.append(block);
        // Above the layers shown above the row
        int at = row;
        while (at > 0 && m_lines[at - 1].block != 0)
            --at;
        insertRows(at, lines, 1, block.id);
    }
    reindex();
    if (!m_lines.isEmpty())
        emit dataChanged(this->index(0), this->index(int(m_lines.size()) - 1), {SeamRole});
    emit changesChanged();
}

void Timelapse::peel(int row)
{
    if (row < 0 || row >= m_lines.size())
        return;
    const Row &line = m_lines[row];
    const auto changed = [this] {
        reindex();
        if (!m_lines.isEmpty())
            emit dataChanged(this->index(0), this->index(int(m_lines.size()) - 1), {PeeledRole, BottomRole});
        emit changesChanged();
    };
    if (const Block *block = blockOf(line)) {
        if (!block->empty) {
            removeBlock(block->id);
            changed();
        }
        return;
    }
    if (line.sha.isEmpty())
        return;
    struct Layer
    {
        LayerBelow below;
        QString error;
    };
    run<Layer>([git = GitRunner(m_workDir), revisions = m_revisions, line = TimelapseLine(line)] {
        Layer result;
        result.below = loadLayerBelow(git, revisions, line, &result.error);
        return result;
    }, [this, generation = m_generation, id = line.id, changed](const Layer &result) {
        // Another revision by now, or the row gone with its layer
        const auto it = std::find_if(m_lines.cbegin(), m_lines.cend(), [id](const Row &r) { return r.id == id; });
        if (generation != m_generation || it == m_lines.cend() || blockOf(*it))
            return;
        setError(result.error);
        if (!result.error.isEmpty())
            return;
        const Row opener = *it;
        Block block;
        block.id = m_nextId++;
        block.parent = opener.block;
        block.sha = opener.sha;
        block.path = opener.origPath;
        block.first = result.below.first;
        block.count = result.below.count;
        block.empty = result.below.lines.isEmpty();
        m_blocks.append(block);
        if (!block.empty) {
            // Above the first of the lines that came in their place
            int at = int(it - m_lines.cbegin());
            while (at > 0 && blockOf(m_lines[at - 1]) == &m_blocks.last())
                --at;
            QList<TimelapseLine> lines = result.below.lines;
            for (TimelapseLine &below : lines)
                below.change = LineChange::Kept;
            insertRows(at, lines, opener.depth + 1, block.id);
        }
        changed();
    });
}

qreal Timelapse::lineAt(qreal row) const
{
    if (m_lines.isEmpty() || row <= 0)
        return 0;
    const int whole = int(row);
    if (whole >= m_lines.size())
        return m_lineOfRow.last() + (m_lines.last().depth > 0 ? 0 : 1);
    const bool removed = m_lines[whole].depth > 0;
    return m_lineOfRow[whole] + (removed ? 0 : row - whole);
}

qreal Timelapse::mapLine(int from, int to, qreal line) const
{
    const int count = int(m_revisions.size());
    if (from < 0 || to < 0 || from >= count || to >= count || from == to)
        return line;
    // Step by step, each one known, or none of them
    for (int i = std::min(from, to) + 1; i <= std::max(from, to); ++i) {
        if (!m_stepRuns.contains(i))
            return line;
    }
    qreal mapped = line;
    if (from < to) {
        for (int i = from + 1; i <= to; ++i)
            mapped = ::mapLine(m_stepRuns.value(i), mapped, true);
    } else {
        for (int i = from; i > to; --i)
            mapped = ::mapLine(m_stepRuns.value(i), mapped, false);
    }
    return mapped;
}

qreal Timelapse::rowOf(qreal line) const
{
    if (m_lines.isEmpty())
        return 0;
    line = std::max(0.0, line);
    const int whole = int(line);
    // The first row of that line that is not a deleted one
    const auto it = std::lower_bound(m_lineOfRow.cbegin(), m_lineOfRow.cend(), whole);
    int row = int(it - m_lineOfRow.cbegin());
    while (row < m_lines.size() && m_lines[row].depth > 0)
        ++row;
    if (row >= m_lines.size())
        return m_lines.size();
    return row + (line - whole);
}

void Timelapse::loadFlow()
{
    m_flowWanted = true;
    if (!m_flow.isEmpty() || m_revisions.isEmpty())
        return;
    const int generation = ++m_flowGeneration;
    run<QList<FlowStep>>([git = GitRunner(m_workDir), revisions = m_revisions] { return loadFileFlow(git, revisions); },
                         [this, generation](const QList<FlowStep> &steps) {
        if (generation != m_flowGeneration)
            return;
        m_flow.clear();
        for (int i = 0; i < steps.size(); ++i)
            m_stepRuns.insert(i, steps[i].runs);
        for (const FlowStep &step : steps) {
            QVariantList runs;
            for (const FlowRun &run : step.runs) {
                runs.append(QVariantMap{{QStringLiteral("kind"), int(run.kind)},
                                        {QStringLiteral("oldStart"), run.oldStart},
                                        {QStringLiteral("oldCount"), run.oldCount},
                                        {QStringLiteral("newStart"), run.newStart},
                                        {QStringLiteral("newCount"), run.newCount}});
            }
            m_flow.append(QVariantMap{{QStringLiteral("lines"), step.lines},
                                      {QStringLiteral("added"), step.added},
                                      {QStringLiteral("changed"), step.changed},
                                      {QStringLiteral("removed"), step.removed},
                                      {QStringLiteral("binary"), step.binary},
                                      {QStringLiteral("runs"), runs}});
        }
        emit flowChanged();
    });
}

QVariantList Timelapse::revisions() const
{
    QVariantList list;
    for (const FileRevision &r : m_revisions) {
        list.append(QVariantMap{
            {QStringLiteral("sha"), r.sha},
            {QStringLiteral("shortSha"), r.sha.left(10)},
            {QStringLiteral("author"), r.author},
            {QStringLiteral("date"), r.date.toString(QStringLiteral("yyyy-MM-dd HH:mm"))},
            {QStringLiteral("time"), r.date.toSecsSinceEpoch()},
            {QStringLiteral("subject"), r.subject},
            {QStringLiteral("path"), r.path},
        });
    }
    return list;
}

int Timelapse::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_lines.size());
}

QVariant Timelapse::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid))
        return {};
    const Row &line = m_lines[index.row()];
    switch (role) {
    case DeletedRole: return line.depth > 0;
    case TextRole: return line.text;
    case LineNoRole: return line.lineNo;
    case RevisionRole: return line.revision;
    case ShortShaRole: return line.sha.left(8);
    case AuthorRole: return line.author;
    case AgeRole:
        if (line.revision < 0 || m_revisions.size() < 2)
            return line.revision < 0 ? 0.0 : 1.0;
        return qreal(line.revision) / qreal(m_revisions.size() - 1);
    case ChangeRole: return int(line.change);
    case DepthRole: return line.depth;
    case PeeledRole: {
        const Block *block = blockOf(line);
        return block && !block->empty;
    }
    case BottomRole: {
        const Block *block = blockOf(line);
        return line.sha.isEmpty() || line.previousSha.isEmpty() || (block && block->empty);
    }
    case SeamRole: return int(line.hidden.size());
    case OrigLineRole: return line.origLine;
    case OpenSeamRole:
        return std::any_of(m_blocks.cbegin(), m_blocks.cend(),
                           [&](const Block &b) { return b.seam && b.id == line.block; });
    }
    return {};
}

QHash<int, QByteArray> Timelapse::roleNames() const
{
    return {
        {DeletedRole, "deleted"},
        {TextRole, "text"},
        {LineNoRole, "lineNo"},
        {RevisionRole, "revision"},
        {ShortShaRole, "shortSha"},
        {AuthorRole, "author"},
        {AgeRole, "age"},
        {ChangeRole, "change"},
        {DepthRole, "depth"},
        {PeeledRole, "peeled"},
        {BottomRole, "lowest"},
        {SeamRole, "seam"},
        {OpenSeamRole, "openSeam"},
        {OrigLineRole, "origLine"},
    };
}
