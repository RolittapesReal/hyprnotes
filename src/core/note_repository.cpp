#include "hn/core/note_repository.h"
#include "hn/core/paths.h"
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <algorithm>
#include <cerrno>
#include <sys/stat.h>

namespace hn::core {

NoteRepository::NoteRepository(QString root, QString recoveryDir, QObject *parent, Worker *worker)
    : QObject(parent), m_root(QDir::cleanPath(QFileInfo(root).absoluteFilePath())),
      m_recovery(recoveryDir.isEmpty() ? paths::stateDir() + "/recovery" : recoveryDir),
      m_worker(worker ? worker : &Worker::shared()) {
    captureSecureRoot(m_root, &m_secureRoot, nullptr);
    m_timer.setSingleShot(true);
    m_timer.setInterval(40);
    connect(&m_timer, &QTimer::timeout, this, &NoteRepository::onFsEvent);
    connect(&m_fsw, &QFileSystemWatcher::fileChanged, this, [this](const QString &path) {
        const QString rel = relOf(path);
        if (m_libWatch && m_libraryWatchedFiles.contains(rel)) m_dirtyLibraryFiles.insert(rel);
        kick();
    });
    connect(&m_fsw, &QFileSystemWatcher::directoryChanged, this, [this](const QString &d) {
        m_dirtyDirs.insert(d);
        kick();
    });
    sweepStaleTemps(m_root); // orphans of killed saves
    sweepStaleTemps(m_recovery.dir());
}

// Debounce with a cap: a continuous writer must still be reported within kMaxWaitMs.
void NoteRepository::kick() {
    constexpr int kMaxWaitMs = 500;
    if (!m_burst.isValid()) m_burst.start();
    if (!m_timer.isActive() || m_burst.elapsed() < kMaxWaitMs) m_timer.start();
}

NoteRepository::~NoteRepository() { m_worker->waitIdle(); }

bool NoteRepository::ensureSecureRoot(QString *error) const {
    if (m_secureRoot.valid) return true;
    SecureRootIdentity candidate;
    if (!captureSecureRoot(m_root, &candidate, error)) return false;
    const QString repoCanonical = QFileInfo(m_root).canonicalFilePath();
    if (repoCanonical.isEmpty() || QDir::cleanPath(repoCanonical) != QDir::cleanPath(candidate.canonicalPath)) {
        if (error) *error = "library root does not match repository path";
        return false;
    }
    // First successful capture pins the selected root for this repository lifetime.
    m_secureRoot = candidate;
    return true;
}

QString NoteRepository::absolutePath(const QString &rel) const {
    if (rel.isEmpty() || QDir::isAbsolutePath(rel)) return {};
    QString abs = QDir::cleanPath(m_root + "/" + rel);
    return abs.startsWith(m_root + "/") ? abs : QString();
}

QString NoteRepository::relOf(const QString &abs) const { return QDir(m_root).relativeFilePath(abs); }

QList<NoteEntry> NoteRepository::list() const {
    QList<NoteEntry> out;
    for (const auto &f : scanNotes(m_root))
        out.append({f.relPath, f.size, QDateTime::fromMSecsSinceEpoch(f.mtimeMs), f.fileId});
    return out;
}

QStringList NoteRepository::folders() const {
    QStringList f;
    scanNotes(m_root, &f);
    return f;
}

NoteSnapshot NoteRepository::read(const QString &rel) {
    return readInternal(rel, false);
}

NoteSnapshot NoteRepository::readForSecureReload(const QString &rel) {
    return readInternal(rel, true);
}

NoteSnapshot NoteRepository::readInternal(const QString &rel, bool refreshGuard) {
    NoteSnapshot s;
    s.relPath = rel;
    QString abs = absolutePath(rel);
    if (abs.isEmpty()) { s.error = "invalid path"; return s; }
    if (auto guard = m_secureSaveGuards.find(rel); guard != m_secureSaveGuards.end()) {
        ConditionalSnapshot disk;
        if (!readConditionalSnapshot(rel, &disk, &s.error)) return s;
        s.bytes = disk.bytes;
        s.fileId = QString::fromUtf8(disk.fileId);
        if (refreshGuard) {
            guard->fileId = disk.fileId;
            guard->sha256 = disk.sha256;
        }
    } else {
        if (!readAll(abs, &s.bytes, &s.error)) return s;
        QFileInfo fi(abs);
        s.mtime = fi.lastModified();
        s.fileId = fileIdOf(abs);
    }
    s.ok = true;
    s.revision = ++m_nextRev;
    State &st = m_state[rel];
    st.hasBaseline = true;
    st.baseHash = contentHash(s.bytes);
    st.baseRev = s.revision;
    st.conflict = st.removed = false;
    st.notifiedHash.clear();
    return s;
}

bool NoteRepository::isSaving(const QString &rel) const { return m_state.value(rel).inflight; }
bool NoteRepository::hasPending(const QString &rel) const { return m_state.value(rel).pending.has_value(); }

static bool hasUnresolvedRecovery(const RecoveryStore &store, const QString &root, const QString &rel,
                                 bool *unavailable = nullptr) {
    if (unavailable) *unavailable = false;
    const QByteArray key = contentHash((root + QChar(0) + rel).toUtf8()).toHex();
    const QByteArray path = QFile::encodeName(store.dir() + "/unresolved/" + QString::fromLatin1(key));
    struct stat st{};
    if (::lstat(path.constData(), &st) == 0) return true;
    if (errno == ENOENT) return false;
    if (unavailable) *unavailable = true;
    return false;
}

static QByteArray recoveryFingerprint(const RecoveryEntry &entry) {
    auto digest = [](const QByteArray &bytes) {
        return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    };
    const QJsonObject identity{{"root", entry.root}, {"rel", entry.relPath},
        {"baseRevision", qint64(entry.baseRevision)}, {"hadDisk", entry.hadDisk},
        {"conflict", entry.conflict}, {"externalAvailable", entry.externalAvailable},
        {"time", entry.time.toString(Qt::ISODateWithMs)}, {"local", digest(entry.local)},
        {"disk", digest(entry.previousDisk)}, {"external", digest(entry.external)}};
    return QCryptographicHash::hash(QJsonDocument(identity).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256);
}

quint64 NoteRepository::save(const QString &rel, const QByteArray &bytes, quint64 baseRev, bool force) {
    Job j{bytes, ++m_nextRev, baseRev, force};
    State &st = m_state[rel];
    const quint64 conditionalRevision = st.conditionalInflight ? st.running.rev : st.lastConditionalRevision;
    if (!force && conditionalRevision && baseRev < conditionalRevision) j.staleAcrossConditional = true;
    if (st.conditionalInflight) {
        j.admissionCaptured = true;
        j.admissionHasBaseline = st.hasBaseline;
        j.admissionHash = st.baseHash;
    }
    st.failed.reset();
    if (st.inflight || st.pending) st.pending = j; // newest local snapshot replaces older pending work
    else start(rel, st, j);
    return j.rev;
}

bool NoteRepository::readConditionalSnapshot(const QString &rel, ConditionalSnapshot *snapshot, QString *error) const {
    if (!snapshot) { if (error) *error = "invalid snapshot output"; return false; }
    if (!ensureSecureRoot(error)) return false;
    SecureFileSnapshot secure;
    if (!readSecureSnapshot(m_secureRoot, rel, &secure, error)) return false;
    snapshot->bytes = std::move(secure.bytes);
    snapshot->fileId = std::move(secure.fileId);
    snapshot->sha256 = std::move(secure.sha256);
    return true;
}

bool NoteRepository::enableSecureSaves(const QString &rel, quint64 expectedBaseRevision,
                                      const ConditionalSnapshot &expectedDisk, QString *error) {
    auto refuse = [error](const QString &why) { if (error) *error = why; return false; };
    if (absolutePath(rel).isEmpty() || !ensureSecureRoot(error)) return refuse(error && !error->isEmpty() ? *error : "library root or note path is unsafe");
    const bool alreadyGuarded = m_secureSaveGuards.contains(rel);
    const State &st = m_state.value(rel);
    if (!st.hasBaseline || st.baseRev != expectedBaseRevision
        || st.inflight || st.pending || st.failed || st.conditionalInflight || st.conflict || st.removed)
        return refuse("note baseline is stale or repository work is unresolved");
    if (QCryptographicHash::hash(expectedDisk.bytes, QCryptographicHash::Sha256) != expectedDisk.sha256
        || expectedDisk.fileId.isEmpty())
        return refuse("provided disk snapshot is incomplete");
    if (st.baseHash != contentHash(expectedDisk.bytes)) return refuse("repository baseline does not match the disk snapshot");
    ConditionalSnapshot actual;
    QString readError;
    if (!readConditionalSnapshot(rel, &actual, &readError)) return refuse("cannot securely validate note: " + readError);
    if (actual.fileId != expectedDisk.fileId || actual.sha256 != expectedDisk.sha256 || actual.bytes != expectedDisk.bytes)
        return refuse("disk snapshot changed before secure save admission");
    if (alreadyGuarded) {
        const auto existing = m_secureSaveGuards.constFind(rel);
        return existing->fileId == actual.fileId && existing->sha256 == actual.sha256
            ? true : refuse("secure save guard is already bound to another disk snapshot");
    }
    if (m_secureSaveGuards.size() >= 256) return refuse("secure save guard capacity reached");
    bool recoveryUnavailable = false;
    if (hasUnresolvedRecovery(m_recovery, m_root, rel, &recoveryUnavailable)) {
        RecoveryEntry entry;
        bool entryExists = false;
        QString recoveryError;
        if (!m_recovery.readUnresolved(m_root, rel, &entry, &entryExists, &recoveryError) || !entryExists)
            return refuse("cannot inspect unresolved recovery draft: " + recoveryError);
        if (!m_watched.contains(rel) || !st.liveRecoveryOwned
            || st.liveRecoveryBaseRev != expectedBaseRevision
            || st.liveRecoveryFingerprint != recoveryFingerprint(entry)
            || !entry.hadDisk || entry.previousDisk != expectedDisk.bytes
            || entry.local == expectedDisk.bytes)
            return refuse("an unresolved recovery draft already exists");
    }
    if (recoveryUnavailable) return refuse("cannot inspect recovery state");
    m_secureSaveGuards.insert(rel, SecureSaveGuard{actual.fileId, actual.sha256});
    if (error) error->clear();
    return true;
}

bool NoteRepository::releaseSecureSaves(const QString &rel) {
    if (!m_secureSaveGuards.contains(rel)) return true;
    if (m_watched.contains(rel)) return false;
    const State &st = m_state.value(rel);
    if (st.inflight || st.pending || st.failed || st.conditionalInflight
        || hasUnresolvedRecovery(m_recovery, m_root, rel)) return false;
    m_secureSaveGuards.remove(rel);
    return true;
}

void NoteRepository::claimLiveRecoveryDraft(const QString &rel, const QByteArray &adoptedLocal,
                                           quint64 expectedBaseRevision) {
    auto state = m_state.find(rel);
    if (state == m_state.end()) return;
    state->liveRecoveryOwned = false;
    state->liveRecoveryBaseRev = 0;
    state->liveRecoveryFingerprint.clear();
    if (!m_watched.contains(rel) || !state->hasBaseline
        || state->baseRev != expectedBaseRevision || state->inflight || state->pending
        || state->failed || state->conditionalInflight) return;
    ConditionalSnapshot disk;
    QString error;
    if (!readConditionalSnapshot(rel, &disk, &error) || contentHash(disk.bytes) != state->baseHash) return;
    RecoveryEntry entry;
    bool exists = false;
    if (!m_recovery.readUnresolved(m_root, rel, &entry, &exists, &error) || !exists
        || !entry.hadDisk || entry.local != adoptedLocal || entry.previousDisk != disk.bytes) return;
    state->liveRecoveryOwned = true;
    state->liveRecoveryBaseRev = expectedBaseRevision;
    state->liveRecoveryFingerprint = recoveryFingerprint(entry);
}

static ConditionalWriteKind publicKind(SecureWriteKind kind) {
    switch (kind) {
    case SecureWriteKind::Saved: return ConditionalWriteKind::Saved;
    case SecureWriteKind::Conflict: case SecureWriteKind::Exists: return ConditionalWriteKind::Conflict;
    case SecureWriteKind::Missing: return ConditionalWriteKind::Missing;
    case SecureWriteKind::InvalidPath: return ConditionalWriteKind::InvalidPath;
    case SecureWriteKind::UnsafePath: return ConditionalWriteKind::UnsafePath;
    case SecureWriteKind::Refused: return ConditionalWriteKind::Refused;
    case SecureWriteKind::IoError: return ConditionalWriteKind::IoError;
    }
    return ConditionalWriteKind::IoError;
}

void NoteRepository::writeConditional(const ConditionalWrite &write, ConditionalReply reply) {
    auto answer = [this, reply](ConditionalWriteResult result) {
        QPointer<NoteRepository> self(this);
        QMetaObject::invokeMethod(this, [self, reply, result = std::move(result)] { if (self && reply) reply(result); }, Qt::QueuedConnection);
    };
    if (write.relativePath.isEmpty() || !absolutePath(write.relativePath).size()) {
        answer({ConditionalWriteKind::InvalidPath, {}, "invalid path", write.relativePath, 0}); return;
    }
    if (write.expectedFileId.isEmpty() != write.expectedSha256.isEmpty()) {
        answer({ConditionalWriteKind::InvalidPath, {}, "incomplete expected snapshot", write.relativePath, 0}); return;
    }
    if (write.expectedFileId.isEmpty()) {
        answer({ConditionalWriteKind::InvalidPath, {}, "conditional replacement requires an expected snapshot; use exclusive create for absent targets", write.relativePath, 0}); return;
    }
    if (write.bytes.size() > 1024 * 1024) {
        answer({ConditionalWriteKind::IoError, {}, "content exceeds 1 MiB limit", write.relativePath, 0}); return;
    }
    if (m_secureSaveGuards.contains(write.relativePath)) {
        answer({ConditionalWriteKind::Refused, {}, "note is owned by a guarded open session", write.relativePath, 0}); return;
    }
    State &state = m_state[write.relativePath];
    if (state.inflight || state.pending) { answer({ConditionalWriteKind::Refused, {}, "repository save already in progress", write.relativePath, 0}); return; }
    const quint64 revision = ++m_nextRev;
    const Job job{write.bytes, revision, 0, false};
    state.inflight = true;
    state.conditionalInflight = true;
    state.running = job;
    struct Input { QString root, rel; SecureRootIdentity identity; Job job; ConditionalWrite request; RecoveryStore recovery; };
    Input in{m_root, write.relativePath, m_secureRoot, job, write, m_recovery};
    QPointer<NoteRepository> self(this);
    m_worker->post(Worker::Save, [self, in, reply] {
        ConditionalWriteResult result;
        result.path = in.rel;
        result.revision = in.job.rev;
        QString error;
        SecureFileSnapshot current;
        bool recoveryUnavailable = false;
        if (hasUnresolvedRecovery(in.recovery, in.root, in.rel, &recoveryUnavailable)) {
            result.kind = ConditionalWriteKind::Refused;
            result.detail = "unresolved recovery draft exists for this note";
        } else if (recoveryUnavailable) {
            result.kind = ConditionalWriteKind::IoError;
            result.detail = "cannot inspect recovery state";
        } else {
        const bool exists = readSecureSnapshot(in.identity, in.rel, &current, &error);
        if (!exists && error != "target missing") {
            result.kind = error.contains("invalid") ? ConditionalWriteKind::InvalidPath : ConditionalWriteKind::UnsafePath;
            result.detail = error;
        } else if (!in.recovery.writePending(in.root, in.rel, in.request.bytes, exists ? &current.bytes : nullptr, 0, &error)) {
            result.kind = ConditionalWriteKind::IoError; result.detail = "recovery copy failed: " + error;
        } else {
            const bool matches = exists && current.fileId == in.request.expectedFileId && current.sha256 == in.request.expectedSha256;
            if (!matches) {
                result.kind = exists ? ConditionalWriteKind::Conflict : ConditionalWriteKind::Missing;
                result.detail = exists ? "target snapshot changed" : "target missing";
                if (exists) {
                    result.actualSha256 = current.sha256;
                    result.actualBytes = current.bytes;
                    if (!in.recovery.writeExternal(in.root, in.rel, current.bytes, &error)) {
                        result.kind = ConditionalWriteKind::IoError; result.detail = "recovery copy failed: " + error;
                    }
                }
            } else {
                auto io = writeSecureConditional(in.identity, in.rel, in.request.bytes,
                    in.request.expectedFileId, in.request.expectedSha256, in.request.permit);
                result.kind = publicKind(io.kind);
                result.detail = io.detail;
                result.actualSha256 = io.actualSha256;
                result.actualBytes = io.actualBytes;
                if (io.kind == SecureWriteKind::Conflict) {
                    if (!in.recovery.writeExternal(in.root, in.rel, io.actualBytes, &error)) {
                        result.kind = ConditionalWriteKind::IoError; result.detail = "recovery copy failed: " + error;
                    }
                } else if (io.kind == SecureWriteKind::Saved) in.recovery.resolve(in.root, in.rel);
            }
        }
        }
        if (QPointer<NoteRepository> s = self; s) QMetaObject::invokeMethod(s.data(), [s, in, result, reply] {
            if (!s) return;
            State &st = s->m_state[in.rel];
            st.inflight = false; st.conditionalInflight = false; st.running = Job{};
            if (result.kind == ConditionalWriteKind::Saved) {
                st.hasBaseline = true; st.baseHash = contentHash(in.request.bytes); st.baseRev = in.job.rev;
                st.lastConditionalRevision = in.job.rev;
                st.conflict = st.removed = false; st.notifiedHash.clear();
                emit s->saved(in.rel, in.job.rev);
            } else if (result.kind == ConditionalWriteKind::Conflict) {
                st.conflict = true;
                emit s->conflict(in.rel, result.actualBytes, in.request.bytes, in.job.rev);
            } else emit s->saveFailed(in.rel, result.detail, in.job.rev);
            if (!s) return;
            auto after = s->m_state.find(in.rel);
            if (after != s->m_state.end() && !after->inflight && after->pending) {
                Job pending = *after->pending; after->pending.reset(); after->failed.reset(); s->start(in.rel, *after, pending);
            } else if (after != s->m_state.end() && !after->inflight && !after->pending && after->recheck) { after->recheck = false; s->m_timer.start(); }
            if (reply) reply(result);
        }, Qt::QueuedConnection);
    });
}

void NoteRepository::createExclusive(const QString &existingFolder, const QString &title, const QByteArray &bytes,
                                     ConditionalReply reply, std::shared_ptr<std::atomic_bool> permit) {
    auto answer = [this, reply](ConditionalWriteResult result) {
        QPointer<NoteRepository> self(this);
        QMetaObject::invokeMethod(this, [self, reply, result = std::move(result)] { if (self && reply) reply(result); }, Qt::QueuedConnection);
    };
    if (bytes.size() > 1024 * 1024) { answer({ConditionalWriteKind::IoError, {}, "content exceeds 1 MiB limit", {}, 0}); return; }
    QString base = title;
    base.replace(QRegularExpression("[/\\\\\\x00-\\x1f]"), " ");
    base = base.trimmed();
    while (base.startsWith('.')) base.remove(0, 1);
    base = base.trimmed();
    if (base.isEmpty()) base = "Untitled";
    base = base.left(120);
    QString folder = existingFolder;
    if (folder == ".") folder.clear();
    if (!folder.isEmpty() && (absolutePath(folder).isEmpty() || folder.split('/').contains(".."))) {
        answer({ConditionalWriteKind::InvalidPath, {}, "invalid folder", {}, 0}); return;
    }
    for (int i = 1; i < 10000; ++i) {
        const QString name = i == 1 ? base + ".md" : base + " " + QString::number(i) + ".md";
        const QString rel = folder.isEmpty() ? name : folder + '/' + name;
        if (m_secureSaveGuards.contains(rel)) continue;
        ConditionalSnapshot existing;
        QString error;
        if (readConditionalSnapshot(rel, &existing, &error)) continue;
        if (error != "target missing") {
            answer({ConditionalWriteKind::UnsafePath, {}, error, rel, 0}); return;
        }
        State &state = m_state[rel];
        if (state.inflight || state.pending) { answer({ConditionalWriteKind::Refused, {}, "repository save already in progress", rel, 0}); return; }
        const quint64 revision = ++m_nextRev;
        const Job job{bytes, revision, 0, false};
        state.inflight = true; state.conditionalInflight = true; state.running = job;
        struct Input { QString root, rel; SecureRootIdentity identity; QByteArray bytes; Job job; RecoveryStore recovery; std::shared_ptr<std::atomic_bool> permit; };
        Input in{m_root, rel, m_secureRoot, bytes, job, m_recovery, permit};
        QPointer<NoteRepository> self(this);
        m_worker->post(Worker::Save, [self, in, reply] {
            ConditionalWriteResult result; result.path = in.rel; result.revision = in.job.rev;
            QString error;
            bool recoveryUnavailable = false;
            if (hasUnresolvedRecovery(in.recovery, in.root, in.rel, &recoveryUnavailable)) {
                result.kind = ConditionalWriteKind::Refused; result.detail = "unresolved recovery draft exists for this note";
            } else if (recoveryUnavailable) {
                result.kind = ConditionalWriteKind::IoError; result.detail = "cannot inspect recovery state";
            } else if (!in.recovery.writePending(in.root, in.rel, in.bytes, nullptr, 0, &error)) {
                result.kind = ConditionalWriteKind::IoError; result.detail = "recovery copy failed: " + error;
            } else {
                auto io = createSecureExclusive(in.identity, in.rel, in.bytes, in.permit);
                result.kind = publicKind(io.kind); result.detail = io.detail;
                if (io.kind == SecureWriteKind::Saved) in.recovery.resolve(in.root, in.rel);
                else if (io.kind == SecureWriteKind::Exists) in.recovery.resolve(in.root, in.rel);
            }
            if (QPointer<NoteRepository> s = self; s) QMetaObject::invokeMethod(s.data(), [s, in, result, reply] {
                if (!s) return;
                State &st = s->m_state[in.rel]; st.inflight = false; st.conditionalInflight = false; st.running = Job{};
                if (result.kind == ConditionalWriteKind::Saved) {
                    st.hasBaseline = true; st.baseHash = contentHash(in.bytes); st.baseRev = in.job.rev;
                    st.lastConditionalRevision = in.job.rev;
                    st.conflict = st.removed = false; st.notifiedHash.clear(); emit s->saved(in.rel, in.job.rev);
                } else emit s->saveFailed(in.rel, result.detail, in.job.rev);
                if (!s) return;
                auto after = s->m_state.find(in.rel);
                if (after != s->m_state.end() && !after->inflight && after->pending) {
                    Job pending = *after->pending; after->pending.reset(); after->failed.reset(); s->start(in.rel, *after, pending);
                } else if (after != s->m_state.end() && !after->inflight && !after->pending && after->recheck) { after->recheck = false; s->m_timer.start(); }
                if (reply) reply(result);
            }, Qt::QueuedConnection);
        });
        return;
    }
    answer({ConditionalWriteKind::IoError, {}, "no free filename", {}, 0});
}

void NoteRepository::retry(const QString &rel) {
    State &st = m_state[rel];
    if (!st.failed) return;
    Job j = *st.failed;
    st.failed.reset();
    if (st.inflight) { if (!st.pending) st.pending = j; }
    else start(rel, st, j);
}

void NoteRepository::start(const QString &rel, State &st, Job job) {
    st.inflight = true;
    st.running = job;
    if (const auto guard = m_secureSaveGuards.constFind(rel); guard != m_secureSaveGuards.cend()) {
        struct SecureInput { QString root, rel; SecureRootIdentity identity; SecureSaveGuard guard; Job job; RecoveryStore store; };
        SecureInput in{m_root, rel, m_secureRoot, *guard, job, m_recovery};
        QPointer<NoteRepository> self(this);
        m_worker->post(Worker::Save, [self, in] {
            Result r;
            SecureFileSnapshot current;
            QString error;
            bool haveCurrent = readSecureSnapshot(in.identity, in.rel, &current, &error);
            if (!haveCurrent && error != "target missing") {
                if (!in.store.writePending(in.root, in.rel, in.job.bytes, nullptr, in.job.baseRev, &error))
                    r.error = "recovery copy failed: " + error;
                else r.error = "cannot securely inspect note: " + error;
            } else if (!in.store.writePending(in.root, in.rel, in.job.bytes,
                                               haveCurrent ? &current.bytes : nullptr,
                                               in.job.baseRev, &error)) {
                r.error = "recovery copy failed: " + error;
            } else {
                QByteArray expectedId = in.guard.fileId;
                QByteArray expectedHash = in.guard.sha256;
                if (in.job.force) {
                    expectedId = haveCurrent ? current.fileId : QByteArray();
                    expectedHash = haveCurrent ? current.sha256 : QByteArray();
                }
                if (!in.job.force && !haveCurrent) {
                    r.kind = Result::Removed;
                    r.error = "file was removed";
                } else {
                    const auto io = writeSecureConditional(in.identity, in.rel, in.job.bytes,
                                                           expectedId, expectedHash);
                    switch (io.kind) {
                    case SecureWriteKind::Saved:
                        r.kind = Result::Saved;
                        r.newHash = contentHash(in.job.bytes);
                        r.newSecureHash = io.committedSha256;
                        r.newFileId = io.committedFileId;
                        in.store.resolve(in.root, in.rel);
                        break;
                    case SecureWriteKind::Conflict:
                    case SecureWriteKind::Exists:
                        r.kind = Result::Conflict;
                        r.external = io.actualBytes;
                        r.error = io.detail;
                        if (!in.store.writeExternal(in.root, in.rel, io.actualBytes, &error)) {
                            r.kind = Result::Failed;
                            r.error = "recovery copy failed: " + error;
                        }
                        break;
                    case SecureWriteKind::Missing:
                        r.kind = Result::Removed;
                        r.error = io.detail;
                        break;
                    default:
                        r.kind = Result::Failed;
                        r.error = io.detail.isEmpty() ? "secure write failed" : io.detail;
                        break;
                    }
                }
            }
            if (QPointer<NoteRepository> s = self; s)
                QMetaObject::invokeMethod(s.data(), [s, in, r] { if (s) s->finish(in.rel, in.job, r); }, Qt::QueuedConnection);
        });
        return;
    }
    QString abs = absolutePath(rel);
    // Everything the task needs is copied: the worker never touches this object.
    struct In { QString root, rel, abs; Job job; bool hasBase = false; QByteArray baseHash; RecoveryStore store; };
    In in{m_root, rel, abs, job,
          job.admissionCaptured ? job.admissionHasBaseline : st.hasBaseline,
          job.admissionCaptured ? job.admissionHash : st.baseHash, m_recovery};
    QPointer<NoteRepository> self(this);
    m_worker->post(Worker::Save, [self, in] {
        Result r;
        QByteArray disk;
        bool exists = !in.abs.isEmpty() && QFileInfo::exists(in.abs);
        QString err;
        if (in.abs.isEmpty()) { r.error = "invalid path"; }
        else if (exists && !readAll(in.abs, &disk, &err)) { r.error = "cannot read current file: " + err; }
        else if (!in.store.writePending(in.root, in.rel, in.job.bytes, exists ? &disk : nullptr, in.job.baseRev, &err)) {
            r.error = "recovery copy failed: " + err; // never write without a recovery copy
        } else if (in.job.staleAcrossConditional && !exists) {
            r.kind = Result::Removed;
            r.error = "file was removed after a conditional write";
        } else if (in.job.staleAcrossConditional && exists) {
            r.kind = Result::Conflict;
            r.external = disk;
            if (!in.store.writeExternal(in.root, in.rel, disk, &err)) { r.kind = Result::Failed; r.error = "recovery copy failed: " + err; }
        } else if (!in.job.force && !exists && in.hasBase) {
            r.kind = Result::Removed;
            r.error = "file was removed";
        } else if (!in.job.force && exists && (!in.hasBase || contentHash(disk) != in.baseHash)) {
            r.kind = Result::Conflict;
            r.external = disk;
            if (!in.store.writeExternal(in.root, in.rel, disk, &err)) { r.kind = Result::Failed; r.error = "recovery copy failed: " + err; }
        } else {
            // Compare-and-swap at the rename itself: the check above used bytes read before the recovery writes.
            QByteArray none, ext;
            const QByteArray *expect = in.job.force ? nullptr : (exists ? &in.baseHash : &none);
            switch (casWrite(in.abs, in.job.bytes, expect, &ext, &err)) {
            case CasResult::Ok: r.kind = Result::Saved; break;
            case CasResult::Mismatch:
                r.kind = Result::Conflict;
                r.external = ext;
                if (!in.store.writeExternal(in.root, in.rel, ext, &err)) { r.kind = Result::Failed; r.error = "recovery copy failed: " + err; }
                break;
            case CasResult::Error: r.error = err.isEmpty() ? "write failed" : err; break;
            }
        }
        if (r.kind == Result::Saved) {
            r.newHash = contentHash(in.job.bytes);
            in.store.resolve(in.root, in.rel);
        }
        if (QPointer<NoteRepository> s = self; s)
            QMetaObject::invokeMethod(s.data(), [s, in, r] { if (s) s->finish(in.rel, in.job, r); }, Qt::QueuedConnection);
    });
}

void NoteRepository::finish(const QString &rel, const Job &job, const Result &r) {
    auto it = m_state.find(rel);
    if (it == m_state.end()) return; // removed/renamed meanwhile
    State &st = *it;
    st.inflight = false;
    st.running = Job{}; // release the saved bytes: only pending/failed jobs need to be kept
    switch (r.kind) {
    case Result::Saved:
        if (auto guard = m_secureSaveGuards.find(rel); guard != m_secureSaveGuards.end()) {
            if (r.newFileId.isEmpty() || r.newSecureHash.isEmpty()) {
                st.failed = job;
                emit saveFailed(rel, "secure commit did not return authenticated file identity", job.rev);
                break;
            }
            guard->fileId = r.newFileId;
            guard->sha256 = r.newSecureHash;
        }
        st.hasBaseline = true; st.baseHash = r.newHash; st.baseRev = job.rev;
        st.conflict = st.removed = false; st.notifiedHash.clear();
        st.liveRecoveryOwned = false;
        st.liveRecoveryBaseRev = 0;
        st.liveRecoveryFingerprint.clear();
        emit saved(rel, job.rev);
        break;
    case Result::Conflict:
        st.conflict = true;
        emit conflict(rel, r.external, job.bytes, job.rev);
        break;
    case Result::Removed: {
        bool first = !st.removed;
        st.removed = true;
        if (first) emit fileRemoved(rel);
        emit saveFailed(rel, r.error, job.rev);
        break;
    }
    case Result::Failed:
        st.failed = job;
        emit saveFailed(rel, r.error, job.rev);
        break;
    }
    // Re-look up: a slot may have mutated the map.
    State &s2 = m_state[rel];
    if (s2.pending) { Job p = *s2.pending; s2.pending.reset(); s2.failed.reset(); start(rel, s2, p); }
    else if (s2.recheck) { s2.recheck = false; m_timer.start(); }
}

QString NoteRepository::create(const QString &folder, const QString &title, const QByteArray &initial, QString *err) {
    QString base = title;
    base.replace(QRegularExpression("[/\\\\\\x00-\\x1f]"), " ");
    base = base.trimmed();
    while (base.startsWith('.')) base.remove(0, 1);
    base = base.trimmed();
    if (base.isEmpty()) base = "Untitled";
    base = base.left(120);
    QString dirRel = QDir::cleanPath(folder);
    if (dirRel == ".") dirRel.clear();
    QString dirAbs = dirRel.isEmpty() ? m_root : absolutePath(dirRel);
    if (dirAbs.isEmpty()) { if (err) *err = "invalid folder"; return {}; }
    if (!QDir().mkpath(dirAbs)) { if (err) *err = "cannot create folder"; return {}; }
    for (int i = 1; i < 10000; ++i) {
        QString name = i == 1 ? base + ".md" : base + " " + QString::number(i) + ".md";
        QString rel = dirRel.isEmpty() ? name : dirRel + "/" + name;
        if (m_secureSaveGuards.contains(rel)) continue;
        QFile f(dirAbs + "/" + name);
        if (QFileInfo::exists(f.fileName())) continue;
        if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            if (QFileInfo::exists(f.fileName())) continue; // lost a race: next suffix
            if (err) *err = f.errorString();
            return {};
        }
        if (f.write(initial) != initial.size() || !f.flush()) { if (err) *err = f.errorString(); f.close(); f.remove(); return {}; }
        f.close();
        State &st = m_state[rel];
        st = State{};
        st.hasBaseline = true; st.baseHash = contentHash(initial); st.baseRev = ++m_nextRev;
        return rel;
    }
    if (err) *err = "no free filename";
    return {};
}

QString NoteRepository::createSecureCopy(const QString &folder, const QString &title,
                                         const QByteArray &bytes, QString *err) {
    if (bytes.size() > 1024 * 1024) { if (err) *err = "content exceeds 1 MiB limit"; return {}; }
    if (!ensureSecureRoot(err)) return {};
    QString base = title;
    base.replace(QRegularExpression("[/\\\\\\x00-\\x1f]"), " ");
    base = base.trimmed();
    while (base.startsWith('.')) base.remove(0, 1);
    base = base.trimmed();
    if (base.isEmpty()) base = "Untitled";
    base = base.left(120);
    QString dirRel = QDir::cleanPath(folder);
    if (dirRel == ".") dirRel.clear();
    if ((!dirRel.isEmpty() && (absolutePath(dirRel).isEmpty() || dirRel.split('/').contains("..")))) {
        if (err) *err = "invalid or unsafe folder";
        return {};
    }
    for (int i = 1; i < 10000; ++i) {
        const QString name = i == 1 ? base + ".md" : base + " " + QString::number(i) + ".md";
        const QString rel = dirRel.isEmpty() ? name : dirRel + '/' + name;
        if (m_secureSaveGuards.contains(rel)) continue;
        const State &destinationState = m_state.value(rel);
        if (destinationState.inflight || destinationState.pending || destinationState.failed
            || destinationState.conditionalInflight) continue;
        RecoveryEntry priorDraft;
        bool hasPriorDraft = false;
        QString error;
        if (!m_recovery.readUnresolved(m_root, rel, &priorDraft, &hasPriorDraft, &error)) {
            if (err) *err = "cannot inspect copy recovery state: " + error;
            return {};
        }
        if (hasPriorDraft) continue;
        ConditionalSnapshot present;
        if (readConditionalSnapshot(rel, &present, &error)) continue;
        if (error != "target missing") { if (err) *err = "cannot securely inspect copy destination: " + error; return {}; }
        if (!m_recovery.writePending(m_root, rel, bytes, nullptr, 0, &error)) {
            if (err) *err = "recovery copy failed: " + error;
            return {};
        }
        const auto io = createSecureExclusive(m_secureRoot, rel, bytes);
        if (io.kind == SecureWriteKind::Exists) { m_recovery.resolve(m_root, rel); continue; }
        if (io.kind != SecureWriteKind::Saved) {
            if (err) *err = io.detail.isEmpty() ? "secure copy failed" : io.detail;
            return {};
        }
        m_recovery.resolve(m_root, rel);
        State &st = m_state[rel];
        st.hasBaseline = true;
        st.baseHash = contentHash(bytes);
        st.baseRev = ++m_nextRev;
        emit libraryChanged(dirRel);
        return rel;
    }
    if (err) *err = "no free filename";
    return {};
}

bool NoteRepository::rename(const QString &rel, const QString &newRel, QString *err) {
    QString a = absolutePath(rel), b = absolutePath(newRel);
    if (a.isEmpty() || b.isEmpty()) { if (err) *err = "invalid path"; return false; }
    if (newRel != rel && m_secureSaveGuards.contains(newRel)) { if (err) *err = "destination has an active secure save guard"; return false; }
    if (m_state.value(rel).inflight || m_state.value(rel).pending) { if (err) *err = "save in progress"; return false; }
    const bool guarded = m_secureSaveGuards.contains(rel);
    if (guarded) {
        if (!renameSecureFile(m_secureRoot, rel, newRel, err)) return false;
        m_secureSaveGuards.insert(newRel, m_secureSaveGuards.take(rel));
    } else {
    if (QFileInfo::exists(b)) { if (err) *err = "destination exists"; return false; }
    QDir().mkpath(QFileInfo(b).absolutePath());
    QFile f(a);
    if (!f.rename(b)) { if (err) *err = f.errorString(); return false; }
    }
    bool wasWatched = m_watched.contains(rel);
    if (m_state.contains(rel)) m_state[newRel] = m_state.take(rel); // before unwatch(): unwatch drops idle state
    unwatch(rel);
    if (wasWatched) watch(newRel);
    emit renamed(rel, newRel);
    return true;
}

bool NoteRepository::remove(const QString &rel, QString *err) {
    QString a = absolutePath(rel);
    if (a.isEmpty()) { if (err) *err = "invalid path"; return false; }
    if (m_state.value(rel).inflight) { if (err) *err = "save in progress"; return false; }
    unwatch(rel);
    QFile f(a);
    if (!f.remove()) { if (err) *err = f.errorString(); return false; }
    m_state.remove(rel);
    return true;
}

void NoteRepository::watch(const QString &rel) {
    QString abs = absolutePath(rel);
    if (abs.isEmpty()) return;
    m_watched.insert(rel);
    if (QFileInfo::exists(abs)) m_fsw.addPath(abs);
    m_fsw.addPath(QFileInfo(abs).absolutePath());
}

void NoteRepository::unwatch(const QString &rel) {
    QString abs = absolutePath(rel);
    m_watched.remove(rel);
    // Closed and idle: drop per-note state so closed notes retain nothing (read() re-establishes the baseline).
    if (auto it = m_state.find(rel); it != m_state.end() && !it->inflight && !it->pending && !it->failed && !it->conflict && !it->removed)
        m_state.erase(it);
    if (abs.isEmpty()) return;
    if (!m_libWatch || !m_libraryWatchedFiles.contains(rel)) m_fsw.removePath(abs);
    QString dir = QFileInfo(abs).absolutePath();
    if (m_libWatch && m_libraryWatchedDirs.contains(dir)) return;
    for (const auto &w : std::as_const(m_watched))
        if (QFileInfo(absolutePath(w)).absolutePath() == dir) return;
    if (!m_libWatch) m_fsw.removePath(dir);
}

void NoteRepository::watchLibrary(bool on) {
    if (!on) {
        m_libWatch = false;
        m_libraryWatchComplete = false;
        m_dirtyLibraryFiles.clear();
        for (const auto &rel : std::as_const(m_libraryWatchedFiles)) {
            if (!m_watched.contains(rel)) m_fsw.removePath(absolutePath(rel));
        }
        m_libraryWatchedFiles.clear();
        for (const auto &dir : std::as_const(m_libraryWatchedDirs)) {
            const bool neededBySession = std::any_of(m_watched.cbegin(), m_watched.cend(), [this, &dir](const QString &rel) {
                return QFileInfo(absolutePath(rel)).absolutePath() == dir;
            });
            if (!neededBySession) m_fsw.removePath(dir);
        }
        m_libraryWatchedDirs.clear();
        return;
    }

    m_libWatch = true;
    m_libraryWatchComplete = true;
    watchLibraryTree(m_root);
}

bool NoteRepository::armLibraryDirectory(const QString &absDir) {
    if (!m_libWatch) return false;
    const QFileInfo info(absDir);
    if (!info.exists() || !info.isDir()) {
        m_libraryWatchComplete = false;
        return false;
    }
    // The selected root may itself be a user-chosen alias. Child symlinks are
    // skipped by the tree traversal and are never followed.
    if (info.isSymLink() && QDir::cleanPath(absDir) != m_root) return true;
    if (m_fsw.directories().contains(absDir) || m_fsw.addPath(absDir)) {
        m_libraryWatchedDirs.insert(absDir);
        return true;
    }
    m_libraryWatchComplete = false;
    return false;
}

bool NoteRepository::armLibraryFile(const QString &rel) {
    if (!m_libWatch || !rel.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) return false;
    const QString abs = absolutePath(rel);
    if (abs.isEmpty()) return false;
    const QFileInfo info(abs);
    if (!info.isFile() || info.isSymLink()) return true;
    if (m_fsw.files().contains(abs) || m_fsw.addPath(abs)) {
        m_libraryWatchedFiles.insert(rel);
        return true;
    }
    m_libraryWatchComplete = false;
    return false;
}

void NoteRepository::watchLibraryTree(const QString &absDir) {
    if (!m_libWatch) return;
    const QFileInfo rootInfo(absDir);
    if (!rootInfo.exists() || !rootInfo.isDir()) {
        m_libraryWatchComplete = false;
        return;
    }
    if (rootInfo.isSymLink() && QDir::cleanPath(absDir) != m_root) return;
    const QString relDir = relOf(absDir);
    const QString prefix = relDir == QStringLiteral(".") ? QString() : relDir + QLatin1Char('/');
    QSet<QString> foundFiles;
    QSet<QString> foundDirs;
    foundDirs.insert(absDir);
    armLibraryDirectory(absDir);
    QDirIterator it(absDir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        const QFileInfo info = it.fileInfo();
        if (info.isSymLink()) continue;
        if (info.isDir()) {
            foundDirs.insert(info.filePath());
            armLibraryDirectory(info.filePath());
        } else if (info.fileName().endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) {
            const QString rel = relOf(info.filePath());
            foundFiles.insert(rel);
            armLibraryFile(rel);
        }
    }
    for (auto it = m_libraryWatchedFiles.begin(); it != m_libraryWatchedFiles.end();) {
        const bool inSubtree = prefix.isEmpty() || *it == relDir || it->startsWith(prefix);
        if (inSubtree && !foundFiles.contains(*it)) {
            if (!m_watched.contains(*it)) m_fsw.removePath(absolutePath(*it));
            it = m_libraryWatchedFiles.erase(it);
        } else {
            ++it;
        }
    }
    for (auto it = m_libraryWatchedDirs.begin(); it != m_libraryWatchedDirs.end();) {
        const QString rel = relOf(*it);
        const bool inSubtree = prefix.isEmpty() || rel == relDir || rel.startsWith(prefix);
        if (inSubtree && !foundDirs.contains(*it)) {
            const bool neededBySession = std::any_of(m_watched.cbegin(), m_watched.cend(), [this, &it](const QString &watchedRel) {
                return QFileInfo(absolutePath(watchedRel)).absolutePath() == *it;
            });
            if (!neededBySession) m_fsw.removePath(*it);
            it = m_libraryWatchedDirs.erase(it);
        } else {
            ++it;
        }
    }
}

bool NoteRepository::isArmed(const QString &rel) const { return m_fsw.files().contains(absolutePath(rel)); }

void NoteRepository::reconcileNow() { m_dirtyDirs.clear(); onFsEvent(); }

// Coalesced handler: re-arm replaced files, then compare each watched note with its baseline.
void NoteRepository::onFsEvent() {
    m_burst.invalidate();
    const auto dirtyDirs = std::exchange(m_dirtyDirs, {});
    auto changedDirs = dirtyDirs;
    const auto dirtyFiles = std::exchange(m_dirtyLibraryFiles, {});
    if (m_libWatch) {
        for (const QString &rel : dirtyFiles) {
            const QString abs = absolutePath(rel);
            if (!abs.isEmpty() && QFileInfo(abs).isFile() && !QFileInfo(abs).isSymLink()) armLibraryFile(rel);
            changedDirs.insert(QFileInfo(abs.isEmpty() ? m_root : abs).absolutePath());
        }
    }
    if (m_libWatch)
        for (const auto &d : changedDirs) {
            if (QDir(d).exists()) {
                QString r = relOf(d);
                if (dirtyDirs.contains(d)) watchLibraryTree(d);
                emit libraryChanged(r == "." ? QString() : r);
            }
        }
    if (m_libWatch)
        for (const QString &rel : dirtyFiles) emit libraryFileChanged(rel);
    const auto watched = m_watched; // copy: slots may unwatch
    for (const auto &rel : watched) {
        if (!m_watched.contains(rel)) continue;
        QString abs = absolutePath(rel);
        bool exists = QFileInfo::exists(abs);
        if (exists && !m_fsw.files().contains(abs)) m_fsw.addPath(abs); // re-arm after atomic replace
        if (!m_fsw.directories().contains(QFileInfo(abs).absolutePath())) m_fsw.addPath(QFileInfo(abs).absolutePath());
        State &st = m_state[rel];
        if (st.inflight) { st.recheck = true; continue; } // our own write may be landing
        if (!exists) {
            if (!st.removed) { st.removed = true; emit fileRemoved(rel); }
            continue;
        }
        st.removed = false;
        if (!st.hasBaseline) continue;
        QByteArray bytes;
        if (!readAll(abs, &bytes, nullptr)) continue;
        QByteArray h = contentHash(bytes);
        if (h == st.baseHash) { st.notifiedHash.clear(); continue; }
        if (h != st.notifiedHash) { st.notifiedHash = h; emit externalChange(rel); }
    }
}

QList<RecoveryEntry> NoteRepository::recoverableDrafts() {
    QList<RecoveryEntry> out;
    for (auto &e : m_recovery.unresolved(m_root)) {
        QByteArray disk;
        QString abs = absolutePath(e.relPath);
        bool exists = !abs.isEmpty() && readAll(abs, &disk, nullptr);
        if (exists && disk == e.local && !e.conflict) { m_recovery.resolve(m_root, e.relPath); continue; }
        out.append(e);
    }
    return out;
}

void NoteRepository::resolveRecovery(const QString &rel) {
    m_recovery.resolve(m_root, rel);
    if (auto it = m_state.find(rel); it != m_state.end()) {
        it->liveRecoveryOwned = false;
        it->liveRecoveryBaseRev = 0;
        it->liveRecoveryFingerprint.clear();
    }
}

} // namespace hn::core
