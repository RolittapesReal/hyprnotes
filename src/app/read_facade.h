#pragma once

#include <QByteArray>
#include <QString>
#include <cstdint>
#include "hn/platform/read_service.h"

namespace hn::app {

class AppController;

enum class ReadError {
    None,
    Disabled,
    InvalidPath,
    Missing,
    NotMarkdown,
    Unreadable,
    TooLarge,
    PersistenceFailure,
    ServiceUnavailable,
    LibraryChanged,
    Io,
    UnsupportedPlatform,
    InvalidUtf8
};

struct ReadSnapshot {
    enum class Source { Disk, OpenSession };
    enum class SaveState { NotOpen, Clean, Dirty, Saving, Failed, Conflict, Removed };

    QString relativePath;
    QByteArray bytes;
    Source source = Source::Disk;
    SaveState state = SaveState::NotOpen;
    QByteArray token; // opaque SHA-256 token; not a compare-and-swap credential
    QByteArray writeRevision; // separate write capability; empty unless editing is enabled
};

struct ReadResult {
    bool ok = false;
    ReadError error = ReadError::None;
    QString detail;
    ReadSnapshot snapshot;
};

struct ReadStatus {
    bool accessEnabled = false;
    std::uint64_t runtimeEpoch = 0;
    QString indexState = QStringLiteral("not_started");
    QString indexDetail;
    QString libraryId;
    QString libraryName;
};

// Read-only app boundary. It owns a persistent, per-configured-library grant and an ephemeral
// runtime epoch. It deliberately does not expose repository reads, which change save baselines.
// Open sessions are served only while their on-disk path still resolves beneath the granted root;
// a removed draft returns Missing until sessions retain a trusted original file identity.
class ReadFacade final {
public:
    static constexpr qint64 kMaxNoteBytes = hn::platform::ReadServiceLimits::MaxNoteBytes;
    static constexpr qint64 kMaxGrantStoreBytes = 64 * 1024;

    ReadFacade(AppController &controller, QString grantStorePath);
    ~ReadFacade();
    ReadFacade(const ReadFacade &) = delete;
    ReadFacade &operator=(const ReadFacade &) = delete;

    ReadStatus getStatus();
    ReadResult readNote(const QString &relativePath);
    ReadError validateNotePath(const QString &relativePath);
    // Controller lifecycle hooks must call false immediately on every configured-root change;
    // per-call path checks cannot observe an A-to-B-to-A change between facade requests.
    ReadError setReadAccessEnabled(bool enabled);
    std::uint64_t runtimeEpoch() const { return m_epoch; }

private:
    struct RootIdentity {
        QString configuredPath;
        QString canonicalPath;
        quint64 device = 0;
        quint64 inode = 0;
        bool valid = false;
        QString key() const;
    };

    RootIdentity currentRoot() const;
    bool refreshGrantForCurrentRoot();
    bool persistGrant(bool enabled, const RootIdentity &root);
    void loadGrant();
    QByteArray tokenFor(const ReadSnapshot &snapshot, const QByteArray &externalDigest) const;
    ReadResult fail(ReadError error, const QString &detail = {}) const;

    AppController &m_controller;
    QString m_storePath;
    QString m_grantedRootKey;
    QString m_grantedConfiguredPath;
    QByteArray m_instanceNonce;
    bool m_enabled = false;
    std::uint64_t m_epoch = 1;
};

} // namespace hn::app
