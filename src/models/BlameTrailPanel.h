#pragma once

#include "core/FileHistory.h"

#include <QAbstractListModel>
#include <QQmlParserStatus>
#include <QThreadPool>
#include <QtQml/qqmlregistration.h>

// One stop on the way a blame is followed back: a file as a commit has
// it, each line with the commit that last changed it (Blame), or what a
// commit did to the file (Commit), against the file blame looks at next.
//
// From a line of a blame the way goes to its commit, with the line's
// origLine, origPath, previousSha and previousPath; from a line a commit
// removed or left alone, to the blame of the file before it, at oldLine
// of previousSha and previousPath. git runs off the UI thread.
class BlameTrailPanel : public QAbstractListModel, public QQmlParserStatus
{
    Q_OBJECT
    QML_ELEMENT
    Q_INTERFACES(QQmlParserStatus)
    Q_PROPERTY(QString workDir MEMBER m_workDir NOTIFY sourceChanged)
    Q_PROPERTY(Kind kind MEMBER m_kind NOTIFY sourceChanged)
    Q_PROPERTY(QString sha MEMBER m_sha NOTIFY sourceChanged)
    Q_PROPERTY(QString path MEMBER m_path NOTIFY sourceChanged)
    // Of a Commit: the file it changed; empty where the file begins
    Q_PROPERTY(QString previousSha MEMBER m_previousSha NOTIFY sourceChanged)
    Q_PROPERTY(QString previousPath MEMBER m_previousPath NOTIFY sourceChanged)
    // The line of the file, 1-based, the way came for
    Q_PROPERTY(int line MEMBER m_line NOTIFY sourceChanged)
    // Its row, once loaded; -1 if it has none
    Q_PROPERTY(int focusRow READ focusRow NOTIFY loaded)
    Q_PROPERTY(QString author READ author NOTIFY loaded)
    Q_PROPERTY(QString date READ date NOTIFY loaded)
    Q_PROPERTY(QString subject READ subject NOTIFY loaded)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY loaded)

public:
    enum Kind { Blame, Commit };
    Q_ENUM(Kind)
    enum RowKind { Line, Hunk, Context, Added, Removed };
    Q_ENUM(RowKind)
    enum Roles {
        KindRole = Qt::UserRole + 1,
        TextRole,
        OldLineRole, // 0 where the row has none
        NewLineRole,
        // Of a blame's line: its commit, and where blame goes on from it
        ShaRole,
        ShortShaRole,
        AuthorRole,
        OrigLineRole,
        OrigPathRole,
        PreviousShaRole,
        PreviousPathRole,
    };

    explicit BlameTrailPanel(QObject *parent = nullptr);
    ~BlameTrailPanel() override;

    void classBegin() override {}
    void componentComplete() override;

    int focusRow() const { return m_focusRow; }
    QString author() const { return m_author; }
    QString date() const { return m_date; }
    QString subject() const { return m_subject; }
    bool busy() const { return m_busy; }
    QString error() const { return m_error; }

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

signals:
    void sourceChanged();
    void loaded();
    void busyChanged();

private:
    struct Row
    {
        RowKind kind = Line;
        QString text;
        int oldLine = 0;
        int newLine = 0;
        TimelapseLine blame;
    };
    struct Content
    {
        QList<Row> rows;
        int focusRow = -1;
        QString author;
        QString date;
        QString subject;
        QString error;
    };
    static Content load(const GitRunner &git, Kind kind, const QString &sha, const QString &path,
                        const QString &previousSha, const QString &previousPath, int line);

    QThreadPool m_pool;
    QString m_workDir;
    Kind m_kind = Blame;
    QString m_sha;
    QString m_path;
    QString m_previousSha;
    QString m_previousPath;
    int m_line = 0;
    bool m_busy = false;
    QList<Row> m_rows;
    int m_focusRow = -1;
    QString m_author;
    QString m_date;
    QString m_subject;
    QString m_error;
};
