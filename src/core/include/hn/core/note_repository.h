#pragma once
#include "hn/core/fs_util.h"
#include "hn/core/recovery_store.h"
#include "hn/core/secure_note_io.h"
#include "hn/core/worker.h"
#include <QByteArray>
#include <QDateTime>
#include <QFileSystemWatcher>
#include <QHash>
#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <optional>
#include <atomic>
#include <memory>
#include <utility>

namespace hn::core {

struct NoteSnapshot {
    bool ok = false;
    QString error;
    QString relPath;
    QByteArray bytes;
    quint64 revision = 0; // repository-assigned id of this disk version (also the new baseline)
    QDateTime mtime;
    QString fileId;
};

struct NoteEntry {
    QString relPath;
    qint64 size = 0;
    QDateTime mtime;
    QString fileId;
};

struct ConditionalWrite {
    QString relativePath;
    QByteArray expectedFileId;
    QByteArray expectedSha256;
    QByteArray bytes;
    std::shared_ptr<std::atomic_bool> permit;
};
struct ConditionalSnapshot {
    QByteArray bytes;
    QByteArray fileId;
    QByteArray sha256;
};
enum class ConditionalWriteKind { Saved, Conflict, Missing, InvalidPath, UnsafePath, IoError, Refused };
struct ConditionalWriteResult {
    ConditionalWriteKind kind = ConditionalWriteKind::IoError;
    QByteArray actualSha256;
    QString detail;
    QString path;
    quint64 revision = 0;
    QByteArray actualBytes;

    ConditionalWriteResult() = default;
    ConditionalWriteResult(ConditionalWriteKind k, QByteArray hash, QString message,
                           QString resultPath, quint64 resultRevision, QByteArray observed = {})
        : kind(k), actualSha256(std::move(hash)), detail(std::move(message)),
          path(std::move(resultPath)), revision(resultRevision), actualBytes(std::move(observed)) {}
};
using ConditionalReply = std::function<void(ConditionalWriteResult)>;

// Library root ownership: listing, versioned reads, async atomic saves with conflict detection,
// recovery copies, create/rename/delete and file watching. All methods run on the owner's (GUI)
// thread; only disk work for saves runs on the shared Worker with self-contained inputs.
class NoteRepository : public QObject {
    Q_OBJECT
public:
    explicit NoteRepository(QString root, QString recoveryDir = {}, QObject *parent = nullptr,
                            Worker *worker = nullptr);
    ~NoteRepository() override;

    QString root() const { return m_root; }
    QString absolutePath(const QString &rel) const; // empty when rel escapes the root

    QList<NoteEntry> list() const;
    QStringList folders() const;
    NoteSnapshot read(const QString &rel); // sets the external-change baseline
    NoteSnapshot readForSecureReload(const QString &rel); // explicit guarded resolution refresh

    // Returns the revision id that saved()/saveFailed()/conflict() will report for this snapshot.
    // baseRevision is recorded in the recovery copy. force=true skips the baseline check
    // (explicit "replace disk" / re-create after delete).
    quint64 save(const QString &rel, const QByteArray &bytes, quint64 baseRevision = 0, bool force = false);
    void writeConditional(const ConditionalWrite &write, ConditionalReply reply);
    bool readConditionalSnapshot(const QString &relativePath, ConditionalSnapshot *snapshot,
                                 QString *error = nullptr) const;
    bool enableSecureSaves(const QString &rel, quint64 expectedBaseRevision,
                           const ConditionalSnapshot &expectedDisk, QString *error = nullptr);
    bool releaseSecureSaves(const QString &rel);
    void claimLiveRecoveryDraft(const QString &rel, const QByteArray &adoptedLocal, quint64 expectedBaseRevision);
    void createExclusive(const QString &existingFolder, const QString &title,
                        const QByteArray &bytes, ConditionalReply reply,
                        std::shared_ptr<std::atomic_bool> permit = {});
    void retry(const QString &rel); // re-submit the last failed snapshot
    bool isSaving(const QString &rel) const;
    bool hasPending(const QString &rel) const;

    QString create(const QString &folder, const QString &title, const QByteArray &initial = {}, QString *err = nullptr);
    QString createSecureCopy(const QString &folder, const QString &title, const QByteArray &bytes, QString *err = nullptr);
    bool rename(const QString &rel, const QString &newRel, QString *err = nullptr);
    bool remove(const QString &rel, QString *err = nullptr);

    void watch(const QString &rel);
    void unwatch(const QString &rel);
    void watchLibrary(bool on = true);
    bool libraryWatchComplete() const { return m_libWatch && m_libraryWatchComplete; }
    bool isArmed(const QString &rel) const; // file watch currently active
    void setDebounceMs(int ms) { m_timer.setInterval(ms); }
    void reconcileNow(); // startup / resume / watch failure

    RecoveryStore &recovery() { return m_recovery; }
    QList<RecoveryEntry> recoverableDrafts(); // unresolved drafts whose content differs from disk
    void resolveRecovery(const QString &rel);

signals:
    void saved(const QString &relPath, quint64 revision);
    void saveFailed(const QString &relPath, const QString &error, quint64 revision);
    void conflict(const QString &relPath, const QByteArray &externalBytes, const QByteArray &localBytes, quint64 revision);
    void externalChange(const QString &relPath);
    void fileRemoved(const QString &relPath);
    void renamed(const QString &oldRel, const QString &newRel);
    void libraryChanged(const QString &relDir);
    void libraryFileChanged(const QString &relPath);

private:
    struct Job {
        QByteArray bytes;
        quint64 rev = 0, baseRev = 0;
        bool force = false;
        bool admissionCaptured = false, admissionHasBaseline = false;
        bool staleAcrossConditional = false;
        QByteArray admissionHash;

        Job() = default;
        Job(QByteArray data, quint64 revision, quint64 baseRevision, bool isForce)
            : bytes(std::move(data)), rev(revision), baseRev(baseRevision), force(isForce) {}
    };
    struct State {
        bool hasBaseline = false, inflight = false, conditionalInflight = false;
        bool conflict = false, removed = false, recheck = false, liveRecoveryOwned = false;
        quint64 liveRecoveryBaseRev = 0;
        QByteArray liveRecoveryFingerprint;
        QByteArray baseHash, notifiedHash;
        quint64 baseRev = 0, lastConditionalRevision = 0;
        Job running;
        std::optional<Job> pending, failed;
    };
    struct Result {
        enum Kind { Saved, Conflict, Removed, Failed } kind = Failed;
        QString error;
        QByteArray external, newHash, newSecureHash, newFileId;
    };
    struct SecureSaveGuard { QByteArray fileId, sha256; };
    void start(const QString &rel, State &st, Job job);
    void finish(const QString &rel, const Job &job, const Result &r);
    void onFsEvent();
    void kick();
    bool armLibraryDirectory(const QString &absDir);
    bool armLibraryFile(const QString &rel);
    bool ensureSecureRoot(QString *error = nullptr) const;
    NoteSnapshot readInternal(const QString &rel, bool refreshGuard);
    void watchLibraryTree(const QString &absDir);
    QString relOf(const QString &abs) const;

    QString m_root;
    mutable SecureRootIdentity m_secureRoot;
    RecoveryStore m_recovery;
    Worker *m_worker;
    QHash<QString, State> m_state;
    QHash<QString, SecureSaveGuard> m_secureSaveGuards;
    QSet<QString> m_watched;
    bool m_libWatch = false;
    bool m_libraryWatchComplete = false;
    QSet<QString> m_libraryWatchedFiles;
    QSet<QString> m_libraryWatchedDirs;
    QSet<QString> m_dirtyDirs;
    QSet<QString> m_dirtyLibraryFiles;
    QFileSystemWatcher m_fsw;
    QTimer m_timer;
    QElapsedTimer m_burst;
    quint64 m_nextRev = 0;
};

} // namespace hn::core
