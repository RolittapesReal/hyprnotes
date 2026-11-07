#pragma once

#include "read_facade.h"
#include "hn/core/note_repository.h"
#include <QObject>
#include <QPointer>
#include <atomic>
#include <memory>
#include <optional>
#include <QElapsedTimer>
#include <QHash>
#include <functional>
#include <QSet>

namespace hn::app {

struct WriteStatus {
    bool accessEnabled = false;
    QString epoch;
};

enum class OperationState { Refused, Accepted, Applied, Saved, Conflict, Failed, EpochExpired };
struct OperationResult {
    QString operationId;
    QString writeEpoch;
    OperationState state = OperationState::Refused;
    QString code;
    bool terminal = true;
    QString path;
    QString detail;
    QString persistence;
};

class NoteSession;
struct ValidatedWriteSnapshot {
    QString relativePath;
    hn::core::ConditionalSnapshot disk;
    QByteArray bytes;
    ReadSnapshot::Source source = ReadSnapshot::Source::Disk;
    ReadSnapshot::SaveState state = ReadSnapshot::SaveState::NotOpen;
    int editorRevision = -1;
    QPointer<NoteSession> session;
    QString epoch;
    QString libraryId;
};

class WriteFacade final : public QObject {
    Q_OBJECT
public:
    WriteFacade(AppController &controller, QString grantStorePath, QObject *parent = nullptr);
    ~WriteFacade() override;
    WriteStatus getStatus();
    ReadError setWriteAccessEnabled(bool enabled);
    ReadError revoke();
    void retireRuntime();
    void rotateRuntime();
    std::shared_ptr<std::atomic_bool> commitPermit();
    QByteArray captureWriteRevision(const QString &path, const ReadSnapshot &returnedSnapshot);
    std::optional<ValidatedWriteSnapshot> validateWriteRevision(const QString &path,
                                                                 const QByteArray &revision,
                                                                 QString *error = nullptr);
    OperationResult createNote(const QString &title, const QString &folder, const QByteArray &content,
                               const QString &operationId, const QString &writeEpoch);
    OperationResult appendNote(const QString &path, const QByteArray &content, const QByteArray &writeRevision,
                               const QString &operationId, const QString &writeEpoch);
    OperationResult updateNote(const QString &path, const QByteArray &content, const QByteArray &writeRevision,
                               const QString &operationId, const QString &writeEpoch);
    OperationResult getOperationStatus(const QString &operationId, const QString &writeEpoch);
    void setMonotonicClockForTesting(std::function<qint64()> clock);

private:
    struct Receipt { OperationResult result; QByteArray payloadHash; qsizetype reservedBytes = 0; };
    AppController &m_controller;
    QString m_storePath;
    QString m_libraryId;
    QString m_epoch;
    bool m_enabled = false;
    bool m_needsRevokePersistence = false;
    QByteArray m_revisionKey;
    std::shared_ptr<std::atomic_bool> m_permit;
    QHash<QString, Receipt> m_receipts;
    QElapsedTimer m_receiptClock;
    std::function<qint64()> m_clock;
    qint64 m_windowStarted = 0;
    qsizetype m_receiptBytes = 0;
    int m_outstanding = 0;
    bool m_rotationPending = false;
    QSet<QString> m_activeOperations;
    QHash<QString, QString> m_activePaths;
    QHash<QString, QMetaObject::Connection> m_repositoryConnections;
    QSet<QString> m_busyPaths;
    bool persist(bool enabled);
    std::optional<ValidatedWriteSnapshot> currentWriteSnapshot(const QString &path,
                                                               QString *error = nullptr);
    OperationResult mutate(int operation, const QString &pathOrTitle, const QString &folderOrContent,
                           const QByteArray &content, const QByteArray &writeRevision,
                           const QString &operationId, const QString &writeEpoch);
    OperationResult refuse(const QString &id, const QString &epoch, const QString &code,
                           const QString &detail = {}) const;
    void finish(const QString &id, const QString &epoch, OperationResult result);
    void trackRepositoryLifetime(const QString &id, const QString &epoch, const QString &path);
    void retireReceiptWindow();
    qint64 now() const;
};

} // namespace hn::app
