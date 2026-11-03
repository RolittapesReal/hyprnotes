#pragma once

#include "hn/core/library_index.h"
#include <QHash>
#include <QSet>
#include <QObject>
#include <QJsonObject>
#include <chrono>
#include <functional>

namespace hn::app {

class AppController;
class ReadFacade;

class ReadSearch final : public QObject {
    Q_OBJECT
public:
    using Reply = std::function<void(QJsonObject)>;

    ReadSearch(AppController &controller, ReadFacade &facade, QObject *parent = nullptr);
    void search(QJsonObject arguments, Reply reply);

private:
    struct Query {
        QString text, folder, tag;
        int limit = 50;
    };
    struct Snapshot {
        QString id;
        QList<hn::core::IndexRow> rows;
        QSet<QString> truncatedPaths;
        Query query;
        QByteArray openFingerprint;
        quint64 generation = 0;
        quint64 epoch = 0;
        quint64 revision = 0;
        qsizetype bytes = 0;
        std::chrono::steady_clock::time_point created;
        std::chrono::steady_clock::time_point touched;
    };
    struct Cursor { QString snapshotId; int offset = 0; };
    struct OpenSnapshot { QList<hn::core::DirtyDoc> dirty; QByteArray fingerprint; QString error; };

    static QJsonObject error(const QString &code, const QString &message);
    static bool parseQuery(const QJsonObject &arguments, Query *query, QString *message);
    static QByteArray fingerprint(const Query &query);
    OpenSnapshot openSnapshot();
    void observeIndex();
    void startSearch(const Query &query, Reply reply);
    void finishSearch(const Query &query, Reply reply, hn::core::SearchPage page,
                      quint64 epoch, quint64 generation, quint64 revision, QByteArray openFingerprint);
    QJsonObject pageFor(Snapshot &snapshot, int offset);
    void addSnapshot(Snapshot snapshot);
    void pruneSnapshots();
    void invalidateSnapshots();

    AppController &m_controller;
    ReadFacade &m_facade;
    hn::core::LibraryIndex *m_index = nullptr;
    bool m_indexConnected = false;
    QHash<QString, Snapshot> m_snapshots;
    QHash<QString, Cursor> m_cursors;
    qsizetype m_snapshotBytes = 0;
    quint64 m_revision = 0;
};

} // namespace hn::app
