#include "read_search.h"

#include "controller.h"
#include "read_facade.h"
#include "note_session.h"
#include "hn/editor/note_editor.h"
#include <QCryptographicHash>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QRandomGenerator>
#include <QSet>
#include <QPlainTextEdit>
#include <QTextEdit>
#include <QTextDocument>
#include <QTimer>
#include <algorithm>
#include <cmath>

namespace hn::app {
namespace {
constexpr int kMaxResults = 2000;
constexpr int kMaxOpenSessions = 128;
constexpr qsizetype kMaxSnapshotBytes = 8 * 1024 * 1024;
constexpr qsizetype kMaxCursorCount = 8000;
constexpr auto kSnapshotTtl = std::chrono::seconds(60);

qsizetype estimateJsonString(const QString &value) {
    return qsizetype(value.toUtf8().size()) * 6 + 2;
}

qsizetype estimateRowJson(const hn::core::IndexRow &row) {
    qsizetype bytes = estimateJsonString(row.relPath) + estimateJsonString(row.title)
        + estimateJsonString(row.folder) + estimateJsonString(row.snippet) + 128;
    for (const QString &tag : row.tags) bytes += estimateJsonString(tag) + 1;
    return bytes;
}

void addField(QByteArray &out, const QByteArray &value) {
    out.append(QByteArray::number(value.size()));
    out.append(':');
    out.append(value);
}

QString randomId() {
    return QString::number(QRandomGenerator::system()->generate64(), 16)
        + QString::number(QRandomGenerator::system()->generate64(), 16);
}

bool folderMatches(const QString &path, const QString &folder) {
    if (folder.isEmpty()) return true;
    return path == folder || path.startsWith(folder + QLatin1Char('/'));
}

QJsonObject rowJson(const hn::core::IndexRow &row, bool metadataTruncated) {
    QJsonArray tags;
    for (const QString &tag : row.tags) tags.append(tag);
    return {{QStringLiteral("path"), row.relPath},
            {QStringLiteral("title"), row.title},
            {QStringLiteral("folder"), row.folder},
            {QStringLiteral("snippet"), row.snippet},
            {QStringLiteral("tags"), tags},
            {QStringLiteral("modifiedMs"), double(row.mtimeMs)},
            {QStringLiteral("dirty"), row.dirty},
            {QStringLiteral("metadataTruncated"), metadataTruncated}};
}

QString readErrorCode(ReadError error) {
    switch (error) {
    case ReadError::Disabled: return QStringLiteral("access_disabled");
    case ReadError::InvalidPath: return QStringLiteral("invalid_path");
    case ReadError::Missing: return QStringLiteral("missing");
    case ReadError::NotMarkdown: return QStringLiteral("not_markdown");
    case ReadError::Unreadable: return QStringLiteral("unreadable");
    case ReadError::TooLarge: return QStringLiteral("too_large");
    case ReadError::PersistenceFailure: return QStringLiteral("persistence_failure");
    case ReadError::ServiceUnavailable: return QStringLiteral("service_unavailable");
    case ReadError::LibraryChanged: return QStringLiteral("grant_changed");
    case ReadError::Io: return QStringLiteral("io_error");
    case ReadError::UnsupportedPlatform: return QStringLiteral("unsupported_platform");
    case ReadError::InvalidUtf8: return QStringLiteral("invalid_utf8");
    case ReadError::None: return {};
    }
    return QStringLiteral("internal_error");
}
}

ReadSearch::ReadSearch(AppController &controller, ReadFacade &facade, QObject *parent)
    : QObject(parent), m_controller(controller), m_facade(facade) {}

QJsonObject ReadSearch::error(const QString &code, const QString &message) {
    return {{QStringLiteral("ok"), false},
            {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), code},
                                                  {QStringLiteral("message"), message}}}};
}

bool ReadSearch::parseQuery(const QJsonObject &arguments, Query *query, QString *message) {
    const QSet<QString> allowed{QStringLiteral("text"), QStringLiteral("limit"), QStringLiteral("cursor"),
                                QStringLiteral("folder"), QStringLiteral("tag")};
    for (auto it = arguments.constBegin(); it != arguments.constEnd(); ++it) {
        if (!allowed.contains(it.key())) {
            if (message) *message = QStringLiteral("search contains an unsupported argument");
            return false;
        }
    }
    const QJsonValue text = arguments.value(QStringLiteral("text"));
    const QJsonValue folder = arguments.value(QStringLiteral("folder"));
    const QJsonValue tag = arguments.value(QStringLiteral("tag"));
    const QJsonValue limit = arguments.value(QStringLiteral("limit"));
    if (text.isUndefined() || limit.isUndefined() || !text.isString() || !limit.isDouble()
        || (!folder.isUndefined() && !folder.isString()) || (!tag.isUndefined() && !tag.isString())) {
        if (message) *message = QStringLiteral("text and limit are required; folder and tag must be strings");
        return false;
    }
    if (text.toString().toUtf8().size() > 4096 || folder.toString().toUtf8().size() > 4096
        || tag.toString().toUtf8().size() > 256) {
        if (message) *message = QStringLiteral("search filters exceed their size limit");
        return false;
    }
    query->text = text.toString().trimmed();
    query->folder = folder.toString();
    query->tag = tag.toString().trimmed().toLower();
    if (query->folder.contains(QChar::Null) || query->folder.contains(QLatin1Char('\\'))
        || query->folder.startsWith(QLatin1Char('/'))) {
        if (message) *message = QStringLiteral("folder must be a library-relative folder path");
        return false;
    }
    const QStringList folderParts = query->folder.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    for (qsizetype i = 0; !query->folder.isEmpty() && i < folderParts.size(); ++i) {
        const QString &part = folderParts[i];
        if (part.isEmpty() || part == QStringLiteral(".") || part == QStringLiteral("..")) {
            if (message) *message = QStringLiteral("folder must be a library-relative folder path");
            return false;
        }
    }
    {
        const double n = limit.toDouble();
        if (n < 1 || n > 50 || std::floor(n) != n) {
            if (message) *message = QStringLiteral("limit must be an integer from 1 to 50");
            return false;
        }
        query->limit = int(n);
    }
    return true;
}

QByteArray ReadSearch::fingerprint(const Query &query) {
    QByteArray material;
    addField(material, query.text.toUtf8());
    addField(material, query.folder.toUtf8());
    addField(material, query.tag.toUtf8());
    addField(material, QByteArray::number(query.limit));
    return QCryptographicHash::hash(material, QCryptographicHash::Sha256);
}

ReadSearch::OpenSnapshot ReadSearch::openSnapshot() {
    OpenSnapshot result;
    QStringList paths = m_controller.openNotes();
    paths.sort();
    if (paths.size() > kMaxOpenSessions) {
        result.error = QStringLiteral("open note snapshot exceeds the session limit");
        return result;
    }
    qsizetype upperBoundBytes = 0;
    QList<NoteSession *> sessions;
    for (const QString &path : paths) {
        NoteSession *session = m_controller.session(path);
        if (!session) continue;
        const qsizetype characters = session->editor()->mode() == hn::editor::Mode::Source
            ? session->editor()->sourceEdit()->document()->characterCount()
            : session->editor()->visualEdit()->document()->characterCount();
        // Each UTF-16 code unit can require up to three UTF-8 bytes. Check the entire open set
        // before asking any editor to serialize Markdown.
        const qsizetype externalBytes = session->externalBytes().size();
        if (characters < 0 || externalBytes > kMaxSnapshotBytes - upperBoundBytes
            || characters > (kMaxSnapshotBytes - upperBoundBytes - externalBytes) / 3) {
            result.error = QStringLiteral("open note snapshot exceeds the 8 MiB limit");
            return result;
        }
        upperBoundBytes += characters * 3 + externalBytes;
        sessions.append(session);
    }

    QByteArray material;
    qsizetype serializedBytes = 0;
    for (NoteSession *session : sessions) {
        const QByteArray bytes = session->editor()->toMarkdownBytes();
        if (bytes.size() > kMaxSnapshotBytes - serializedBytes) {
            result.error = QStringLiteral("open note snapshot exceeds the 8 MiB limit");
            return result;
        }
        serializedBytes += bytes.size();
        addField(material, session->rel().toUtf8());
        addField(material, QByteArray::number(int(session->state())));
        addField(material, QCryptographicHash::hash(bytes, QCryptographicHash::Sha256));
        const QByteArray external = session->externalBytes();
        if (external.size() > kMaxSnapshotBytes - serializedBytes) {
            result.error = QStringLiteral("open note snapshot exceeds the 8 MiB limit");
            return result;
        }
        serializedBytes += external.size();
        addField(material, QCryptographicHash::hash(external, QCryptographicHash::Sha256));
        if (session->dirty()) result.dirty.append({session->rel(), QString::fromUtf8(bytes.constData(), bytes.size())});
    }
    result.fingerprint = QCryptographicHash::hash(material, QCryptographicHash::Sha256);
    return result;
}

void ReadSearch::search(QJsonObject arguments, Reply reply) {
    if (!reply) return;
    pruneSnapshots();
    const ReadStatus readStatus = m_facade.getStatus();
    if (!readStatus.accessEnabled) {
        reply(error(QStringLiteral("access_disabled"), QStringLiteral("Read access is disabled for this library.")));
        return;
    }

    if (m_controller.hasIndex() && !m_controller.repo().libraryWatchComplete()) {
        reply(error(QStringLiteral("index_unavailable"), QStringLiteral("Library change tracking is unavailable.")));
        return;
    }

    const QJsonValue cursorValue = arguments.value(QStringLiteral("cursor"));
    if (!cursorValue.isUndefined() && (!cursorValue.isString() || cursorValue.toString().toUtf8().size() > 4096)) {
        reply(error(QStringLiteral("invalid_argument"), QStringLiteral("cursor must be a string")));
        return;
    }
    const QString cursorToken = cursorValue.toString();
    if (!cursorToken.isEmpty()) {
        const auto cursorIt = m_cursors.constFind(cursorToken);
        if (cursorIt == m_cursors.cend()) {
            reply(error(QStringLiteral("stale_cursor"), QStringLiteral("This search cursor expired or is no longer available.")));
            return;
        }
        auto snapshotIt = m_snapshots.find(cursorIt->snapshotId);
        if (snapshotIt == m_snapshots.end()) {
            m_cursors.remove(cursorToken);
            reply(error(QStringLiteral("stale_cursor"), QStringLiteral("This search cursor expired or is no longer available.")));
            return;
        }
        Snapshot &snapshot = snapshotIt.value();
        Query query = snapshot.query;
        const bool hasQueryFields = arguments.contains(QStringLiteral("text")) || arguments.contains(QStringLiteral("folder"))
            || arguments.contains(QStringLiteral("tag")) || arguments.contains(QStringLiteral("limit"));
        if (hasQueryFields) {
            QString message;
            Query supplied;
            if (!parseQuery(arguments, &supplied, &message) || fingerprint(supplied) != fingerprint(snapshot.query)) {
                reply(error(QStringLiteral("invalid_argument"), QStringLiteral("cursor search filters must match the original request")));
                return;
            }
            query = supplied;
        }
        m_index = m_controller.index();
        observeIndex();
        const auto currentStatus = m_facade.getStatus();
        const auto open = openSnapshot();
        if (!open.error.isEmpty()) {
            reply(error(QStringLiteral("stale_cursor"), QStringLiteral("The open notes changed beyond the cursor snapshot limits.")));
            return;
        }
        if (!currentStatus.accessEnabled || currentStatus.runtimeEpoch != snapshot.epoch
            || m_index->syncStatus().state != hn::core::IndexSyncState::Ready
            || m_index->syncStatus().generation != snapshot.generation
            || m_revision != snapshot.revision || open.fingerprint != snapshot.openFingerprint) {
            reply(error(QStringLiteral("stale_cursor"), QStringLiteral("The library index or open notes changed; start a new search.")));
            return;
        }
        snapshot.touched = std::chrono::steady_clock::now();
        const int offset = cursorIt->offset;
        reply(pageFor(snapshot, offset));
        return;
    }

    Query query;
    QString message;
    if (!parseQuery(arguments, &query, &message)) {
        reply(error(QStringLiteral("invalid_argument"), message));
        return;
    }
    startSearch(query, std::move(reply));
}

void ReadSearch::startSearch(const Query &query, Reply reply) {
    const ReadStatus status = m_facade.getStatus();
    if (!status.accessEnabled) {
        reply(error(QStringLiteral("access_disabled"), QStringLiteral("Read access is disabled for this library.")));
        return;
    }
    m_index = m_controller.index();
    observeIndex();
    if (!m_controller.repo().libraryWatchComplete()) {
        reply(error(QStringLiteral("index_unavailable"), QStringLiteral("Library change tracking is unavailable.")));
        return;
    }
    const auto sync = m_index->syncStatus();
    if (sync.state == hn::core::IndexSyncState::Ready) {
        const OpenSnapshot open = openSnapshot();
        if (!open.error.isEmpty()) {
            reply(error(QStringLiteral("query_too_broad"), open.error));
            return;
        }
        const QPointer<ReadSearch> self(this);
        const quint64 epoch = status.runtimeEpoch;
        const quint64 generation = sync.generation;
        const quint64 revision = m_revision;
        hn::core::IndexQuery indexQuery;
        indexQuery.text = query.text;
        indexQuery.folder = query.folder;
        indexQuery.tag = query.tag;
        indexQuery.limit = kMaxResults;
        indexQuery.resultByteLimit = kMaxSnapshotBytes;
        m_index->searchIndependent(indexQuery, [self, query, reply = std::move(reply), epoch, generation,
                                                revision, fingerprint = open.fingerprint](hn::core::SearchPage page) mutable {
            if (self) self->finishSearch(query, std::move(reply), std::move(page), epoch, generation, revision,
                                         fingerprint);
        });
        return;
    }
    if (sync.state == hn::core::IndexSyncState::Unavailable) {
        reply(error(QStringLiteral("index_unavailable"), sync.error.isEmpty()
                    ? QStringLiteral("The library index is unavailable.") : sync.error));
        return;
    }

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    const QPointer<ReadSearch> self(this);
    auto completion = std::make_shared<Reply>(std::move(reply));
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(m_index, &hn::core::LibraryIndex::syncStatusChanged, timer,
                          [self, timer, query, completion, connection](const hn::core::IndexSyncStatus &next) mutable {
        if (!timer->isActive()) return;
        if (next.state == hn::core::IndexSyncState::Syncing || next.state == hn::core::IndexSyncState::NotStarted) return;
        timer->stop();
        QObject::disconnect(*connection);
        if (!self) { timer->deleteLater(); return; }
        if (next.state == hn::core::IndexSyncState::Unavailable) {
            (*completion)(error(QStringLiteral("index_unavailable"), next.error.isEmpty()
                                ? QStringLiteral("The library index is unavailable.") : next.error));
        } else {
            QTimer::singleShot(0, self, [self, query, completion] () mutable {
                if (self) self->startSearch(query, std::move(*completion));
            });
        }
        timer->deleteLater();
    });
    connect(timer, &QTimer::timeout, timer, [timer, connection, completion] {
        QObject::disconnect(*connection);
        (*completion)(error(QStringLiteral("index_timeout"), QStringLiteral("The library index did not become ready within four seconds.")));
        timer->deleteLater();
    });
    timer->start(4000);
}

void ReadSearch::observeIndex() {
    if (!m_index || m_indexConnected) return;
    m_indexConnected = true;
    connect(m_index, &hn::core::LibraryIndex::syncStatusChanged, this,
            [this](const hn::core::IndexSyncStatus &status) {
        if (status.state != hn::core::IndexSyncState::Ready) invalidateSnapshots();
    });
    connect(m_index, &hn::core::LibraryIndex::synced, this,
            [this](quint64, int, int, int) { invalidateSnapshots(); });
    connect(m_index, &hn::core::LibraryIndex::pathUpdated, this,
            [this](const QString &, quint64) { invalidateSnapshots(); });
    connect(&m_controller, &AppController::notesChanged, this, [this] { invalidateSnapshots(); });
    connect(&m_controller, &AppController::readAccessChanged, this, [this] { invalidateSnapshots(); });
}

void ReadSearch::finishSearch(const Query &query, Reply reply, hn::core::SearchPage page,
                              quint64 epoch, quint64 generation, quint64 revision,
                              QByteArray openFingerprint) {
    if (!reply) return;
    if (!page.error.isEmpty()) {
        reply(error(QStringLiteral("index_unavailable"), page.error.left(300)));
        return;
    }
    const ReadStatus currentReadStatus = m_facade.getStatus();
    const auto currentIndexStatus = m_index->syncStatus();
    const OpenSnapshot currentOpen = openSnapshot();
    if (!currentReadStatus.accessEnabled || currentReadStatus.runtimeEpoch != epoch
        || currentIndexStatus.state != hn::core::IndexSyncState::Ready || currentIndexStatus.generation != generation
        || m_revision != revision || currentOpen.error.size() || currentOpen.fingerprint != openFingerprint) {
        reply(error(QStringLiteral("stale_snapshot"), QStringLiteral("The library or open notes changed during search; try again.")));
        return;
    }
    if (page.resultLimitExceeded) {
        reply(error(QStringLiteral("query_too_broad"), QStringLiteral("Search results exceed the 8 MiB snapshot limit.")));
        return;
    }
    if (page.hasMore) {
        reply(error(QStringLiteral("query_too_broad"), QStringLiteral("Search matches more than 2,000 indexed notes. Add a search term to narrow it.")));
        return;
    }

    QList<hn::core::IndexRow> rows = hn::core::LibraryIndex::mergeDirty(std::move(page.rows), currentOpen.dirty, query.text);
    if (query.text.isEmpty()) {
        for (const auto &draft : currentOpen.dirty) {
            bool present = false;
            for (const auto &row : rows) if (row.relPath == draft.relPath) { present = true; break; }
            if (present) continue;
            const auto meta = hn::core::extractMeta(QFileInfo(draft.relPath).completeBaseName(), draft.text.toUtf8());
            QString folder = QFileInfo(draft.relPath).path();
            if (folder == QStringLiteral(".")) folder.clear();
            hn::core::IndexRow row;
            row.relPath = draft.relPath;
            row.title = meta.title;
            row.tags = meta.tags;
            row.folder = folder;
            row.snippet = draft.text.left(100).simplified();
            row.dirty = true;
            rows.append(std::move(row));
        }
    }
    QList<hn::core::IndexRow> safeRows;
    QSet<QString> truncatedPaths;
    safeRows.reserve(rows.size());
    for (auto &row : rows) {
        const ReadError validation = m_facade.validateNotePath(row.relPath);
        if (validation == ReadError::Disabled || validation == ReadError::LibraryChanged) {
            reply(error(readErrorCode(validation), QStringLiteral("Read access changed during search.")));
            return;
        }
        if (validation != ReadError::None && validation != ReadError::TooLarge) continue;
        if (!folderMatches(row.folder, query.folder)) continue;
        if (!query.tag.isEmpty() && !row.tags.contains(query.tag)) continue;
        if (row.relPath.size() > 4096) continue;
        bool metadataTruncated = row.title.size() > 512 || row.snippet.size() > 1024 || row.tags.size() > 100;
        row.title = row.title.left(512);
        row.snippet = row.snippet.left(1024);
        if (row.tags.size() > 100) row.tags = row.tags.mid(0, 100);
        for (QString &tag : row.tags) {
            if (tag.size() > 128) metadataTruncated = true;
            tag = tag.left(128);
        }
        if (metadataTruncated) truncatedPaths.insert(row.relPath);
        safeRows.append(std::move(row));
    }
    std::stable_sort(safeRows.begin(), safeRows.end(), [](const auto &a, const auto &b) { return a.relPath < b.relPath; });
    if (safeRows.size() > kMaxResults) {
        reply(error(QStringLiteral("query_too_broad"), QStringLiteral("Search matches more than 2,000 notes after including open drafts.")));
        return;
    }

    Snapshot snapshot;
    snapshot.id = randomId();
    while (m_snapshots.contains(snapshot.id)) snapshot.id = randomId();
    snapshot.rows = std::move(safeRows);
    snapshot.truncatedPaths = std::move(truncatedPaths);
    snapshot.query = query;
    snapshot.openFingerprint = std::move(openFingerprint);
    snapshot.generation = generation;
    snapshot.epoch = epoch;
    snapshot.revision = revision;
    snapshot.touched = std::chrono::steady_clock::now();
    snapshot.created = snapshot.touched;
    for (const auto &row : snapshot.rows) {
        snapshot.bytes += estimateRowJson(row);
        if (snapshot.bytes > kMaxSnapshotBytes - 65536) {
            reply(error(QStringLiteral("query_too_broad"), QStringLiteral("Search results exceed the 8 MiB snapshot limit.")));
            return;
        }
    }
    const QJsonObject response = pageFor(snapshot, 0);
    if (!snapshot.rows.isEmpty() && snapshot.rows.size() > query.limit) addSnapshot(std::move(snapshot));
    reply(response);
}

QJsonObject ReadSearch::pageFor(Snapshot &snapshot, int offset) {
    QJsonArray rows;
    const int end = qMin(offset + snapshot.query.limit, snapshot.rows.size());
    for (int i = offset; i < end; ++i) {
        const auto &row = snapshot.rows.at(i);
        rows.append(rowJson(row, snapshot.truncatedPaths.contains(row.relPath)));
    }
    QString next;
    if (end < snapshot.rows.size()) {
        next = randomId();
        while (m_cursors.contains(next)) next = randomId();
        m_cursors.insert(next, {snapshot.id, end});
        if (m_cursors.size() > kMaxCursorCount) {
            pruneSnapshots();
            while (m_cursors.size() > kMaxCursorCount) m_cursors.erase(m_cursors.begin());
        }
    }
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("result"), QJsonObject{{QStringLiteral("rows"), rows},
                                                   {QStringLiteral("nextCursor"), next}}}};
}

void ReadSearch::addSnapshot(Snapshot snapshot) {
    pruneSnapshots();
    while (!m_snapshots.isEmpty() && (m_snapshots.size() >= 4 || m_snapshotBytes + snapshot.bytes > kMaxSnapshotBytes)) {
        auto oldest = m_snapshots.begin();
        for (auto it = m_snapshots.begin(); it != m_snapshots.end(); ++it)
            if (it->touched < oldest->touched) oldest = it;
        const QString id = oldest.key();
        m_snapshotBytes -= oldest->bytes;
        m_snapshots.erase(oldest);
        for (auto it = m_cursors.begin(); it != m_cursors.end();) {
            if (it->snapshotId == id) it = m_cursors.erase(it); else ++it;
        }
    }
    if (snapshot.bytes > kMaxSnapshotBytes) return;
    m_snapshotBytes += snapshot.bytes;
    const QString id = snapshot.id;
    m_snapshots.insert(id, std::move(snapshot));
}

void ReadSearch::pruneSnapshots() {
    const auto now = std::chrono::steady_clock::now();
    for (auto it = m_snapshots.begin(); it != m_snapshots.end();) {
        if (now - it->created <= kSnapshotTtl) { ++it; continue; }
        const QString id = it.key();
        m_snapshotBytes -= it->bytes;
        it = m_snapshots.erase(it);
        for (auto cursor = m_cursors.begin(); cursor != m_cursors.end();) {
            if (cursor->snapshotId == id) cursor = m_cursors.erase(cursor); else ++cursor;
        }
    }
}

void ReadSearch::invalidateSnapshots() {
    ++m_revision;
    m_snapshots.clear();
    m_cursors.clear();
    m_snapshotBytes = 0;
}

} // namespace hn::app
