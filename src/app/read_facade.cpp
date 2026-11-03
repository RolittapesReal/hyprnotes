#include "read_facade.h"

#include "controller.h"
#include "note_session.h"
#include "hn/editor/note_editor.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QSaveFile>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __linux__
#include <fcntl.h>
#include <linux/openat2.h>
#include <sys/syscall.h>
#endif

namespace hn::app {
namespace {
constexpr int kStoreVersion = 1;
constexpr int kMaxPathBytes = 4096;

QString absoluteClean(const QString &path) {
    if (path.isEmpty()) return {};
    return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

QByteArray digest(const QByteArray &bytes) {
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

void addField(QByteArray &buffer, const QByteArray &value) {
    buffer.append(QByteArray::number(value.size()));
    buffer.append(':');
    buffer.append(value);
}

QByteArray sourceName(ReadSnapshot::Source source) {
    return source == ReadSnapshot::Source::Disk ? QByteArrayLiteral("disk") : QByteArrayLiteral("open_session");
}

QByteArray stateName(ReadSnapshot::SaveState state) {
    switch (state) {
    case ReadSnapshot::SaveState::NotOpen: return QByteArrayLiteral("not_open");
    case ReadSnapshot::SaveState::Clean: return QByteArrayLiteral("clean");
    case ReadSnapshot::SaveState::Dirty: return QByteArrayLiteral("dirty");
    case ReadSnapshot::SaveState::Saving: return QByteArrayLiteral("saving");
    case ReadSnapshot::SaveState::Failed: return QByteArrayLiteral("failed");
    case ReadSnapshot::SaveState::Conflict: return QByteArrayLiteral("conflict");
    case ReadSnapshot::SaveState::Removed: return QByteArrayLiteral("removed");
    }
    return QByteArrayLiteral("unknown");
}

ReadSnapshot::SaveState saveState(NoteSession::State state) {
    switch (state) {
    case NoteSession::State::Clean: return ReadSnapshot::SaveState::Clean;
    case NoteSession::State::Dirty: return ReadSnapshot::SaveState::Dirty;
    case NoteSession::State::Saving: return ReadSnapshot::SaveState::Saving;
    case NoteSession::State::Failed: return ReadSnapshot::SaveState::Failed;
    case NoteSession::State::Conflict: return ReadSnapshot::SaveState::Conflict;
    case NoteSession::State::Removed: return ReadSnapshot::SaveState::Removed;
    }
    return ReadSnapshot::SaveState::NotOpen;
}

bool validRelativePath(const QString &path, QByteArray *encoded) {
    if (path.isEmpty() || path.contains(QChar::Null) || path.contains(QLatin1Char('\\')) || QDir::isAbsolutePath(path)) return false;
    *encoded = path.toUtf8();
    if (encoded->isEmpty() || encoded->size() > kMaxPathBytes || encoded->contains('\0')) return false;
    const auto parts = path.split(QLatin1Char('/'), Qt::KeepEmptyParts);
    for (const QString &part : parts)
        if (part.isEmpty() || part == QStringLiteral(".") || part == QStringLiteral("..")) return false;
    return true;
}

ReadError readBeneathRoot(const QString &rootPath, quint64 expectedDevice, quint64 expectedInode,
                          const QByteArray &relative, QByteArray *bytes, QString *detail) {
#if !defined(__linux__) || !defined(SYS_openat2)
    Q_UNUSED(rootPath)
    Q_UNUSED(expectedDevice)
    Q_UNUSED(expectedInode)
    Q_UNUSED(relative)
    Q_UNUSED(bytes)
    if (detail) *detail = QStringLiteral("race-safe descriptor-relative reads are unavailable on this platform");
    return ReadError::UnsupportedPlatform;
#else
    const QByteArray encodedRoot = QFile::encodeName(rootPath);
    int directory = ::open(encodedRoot.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (directory < 0) {
        if (detail) *detail = QString::fromLocal8Bit(std::strerror(errno));
        return errno == ENOENT ? ReadError::LibraryChanged : ReadError::Unreadable;
    }
    struct stat rootStat{};
    if (::fstat(directory, &rootStat) != 0 || quint64(rootStat.st_dev) != expectedDevice
        || quint64(rootStat.st_ino) != expectedInode || !S_ISDIR(rootStat.st_mode)) {
        ::close(directory);
        if (detail) *detail = QStringLiteral("selected library root changed during the read");
        return ReadError::LibraryChanged;
    }
    open_how how{};
    how.flags = O_RDONLY | O_CLOEXEC | O_NONBLOCK;
    how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS;
    const int target = int(::syscall(SYS_openat2, directory, relative.constData(), &how, sizeof(how)));
    const int openError = errno;
    ::close(directory);
    if (target < 0) {
        if (detail) *detail = QString::fromLocal8Bit(std::strerror(openError));
        if (openError == ELOOP || openError == EXDEV) return ReadError::InvalidPath;
        if (openError == ENOENT || openError == ENOTDIR) return ReadError::Missing;
        if (openError == EACCES || openError == EPERM) return ReadError::Unreadable;
        if (openError == ENOSYS || openError == EINVAL || openError == E2BIG) return ReadError::UnsupportedPlatform;
        return ReadError::Io;
    }
    struct stat st{};
    if (::fstat(target, &st) != 0) {
        if (detail) *detail = QString::fromLocal8Bit(std::strerror(errno));
        ::close(target);
        return ReadError::Io;
    }
    if (!S_ISREG(st.st_mode)) {
        ::close(target);
        return ReadError::NotMarkdown;
    }
    if ((st.st_mode & 0444) == 0 || st.st_size < 0) {
        ::close(target);
        return ReadError::Unreadable;
    }
    if (st.st_size > ReadFacade::kMaxNoteBytes) {
        ::close(target);
        return ReadError::TooLarge;
    }

    if (!bytes) { ::close(target); return ReadError::None; }

    QByteArray content;
    content.reserve(int(qMin<off_t>(st.st_size, ReadFacade::kMaxNoteBytes)));
    char chunk[16 * 1024];
    for (;;) {
        const ssize_t count = ::read(target, chunk, sizeof(chunk));
        if (count < 0) {
            if (errno == EINTR) continue;
            if (detail) *detail = QString::fromLocal8Bit(std::strerror(errno));
            ::close(target);
            return ReadError::Io;
        }
        if (count == 0) break;
        if (content.size() + count > ReadFacade::kMaxNoteBytes) {
            ::close(target);
            return ReadError::TooLarge;
        }
        content.append(chunk, qsizetype(count));
    }
    ::close(target);
    *bytes = std::move(content);
    return ReadError::None;
#endif
}
}

QString ReadFacade::RootIdentity::key() const {
    if (!valid) return {};
    return canonicalPath + QLatin1Char('#') + QString::number(device) + QLatin1Char(':') + QString::number(inode);
}

ReadFacade::ReadFacade(AppController &controller, QString grantStorePath)
    : m_controller(controller), m_storePath(std::move(grantStorePath)) {
    QByteArray nonce(sizeof(quint64), Qt::Uninitialized);
    const quint64 random = QRandomGenerator::system()->generate64();
    std::memcpy(nonce.data(), &random, sizeof(random));
    m_instanceNonce = std::move(nonce);
    loadGrant();
}

ReadFacade::~ReadFacade() = default;

ReadFacade::RootIdentity ReadFacade::currentRoot() const {
    RootIdentity result;
    result.configuredPath = absoluteClean(m_controller.settings().notesFolder);
    if (result.configuredPath.isEmpty() || result.configuredPath != absoluteClean(m_controller.notesRoot())) return result;
    QFileInfo rootInfo(result.configuredPath);
    result.canonicalPath = rootInfo.canonicalFilePath();
    if (result.canonicalPath.isEmpty() || !rootInfo.isDir()) return result;
    struct stat st{};
    const QByteArray encoded = QFile::encodeName(result.canonicalPath);
    if (::stat(encoded.constData(), &st) != 0 || !S_ISDIR(st.st_mode)) return result;
    result.device = quint64(st.st_dev);
    result.inode = quint64(st.st_ino);
    result.valid = true;
    return result;
}

void ReadFacade::loadGrant() {
    const QFileInfo info(m_storePath);
    if (!info.exists()) return;
    struct stat st{};
    const QByteArray path = QFile::encodeName(m_storePath);
    if (::lstat(path.constData(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::getuid()
        || (st.st_mode & 0077) != 0 || (st.st_mode & 0400) == 0 || st.st_size < 0 || st.st_size > kMaxGrantStoreBytes) {
        return;
    }
    QFile file(m_storePath);
    if (!file.open(QIODevice::ReadOnly)) return;
    const QByteArray raw = file.read(kMaxGrantStoreBytes + 1);
    if (raw.size() > kMaxGrantStoreBytes) return;
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) return;
    const QJsonObject obj = doc.object();
    if (obj.value(QStringLiteral("version")).toInt() != kStoreVersion
        || !obj.value(QStringLiteral("enabled")).isBool()) return;
    if (!obj.value(QStringLiteral("enabled")).toBool()) return;
    m_grantedConfiguredPath = obj.value(QStringLiteral("configuredPath")).toString();
    m_grantedRootKey = obj.value(QStringLiteral("rootKey")).toString();
    const RootIdentity root = currentRoot();
    if (!root.valid || root.configuredPath != m_grantedConfiguredPath || root.key() != m_grantedRootKey) {
        ++m_epoch;
        persistGrant(false, root);
        return;
    }
    m_enabled = true;
}

bool ReadFacade::persistGrant(bool enabled, const RootIdentity &root) {
    const QFileInfo storeInfo(m_storePath);
    if (storeInfo.exists()) {
        struct stat st{};
        const QByteArray encoded = QFile::encodeName(m_storePath);
        if (::lstat(encoded.constData(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::getuid()) return false;
    }
    const QString parent = QFileInfo(m_storePath).absolutePath();
    if (!QDir().mkpath(parent)) return false;
    QSaveFile file(m_storePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) return false;
    const QJsonObject obj{{QStringLiteral("version"), kStoreVersion},
                          {QStringLiteral("enabled"), enabled},
                          {QStringLiteral("configuredPath"), root.configuredPath},
                          {QStringLiteral("rootKey"), root.key()}};
    const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if (bytes.size() > kMaxGrantStoreBytes || file.write(bytes) != bytes.size()
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) || !file.commit()) return false;
    return true;
}

bool ReadFacade::refreshGrantForCurrentRoot() {
    if (!m_enabled) return false;
    const RootIdentity root = currentRoot();
    if (root.valid && root.configuredPath == m_grantedConfiguredPath && root.key() == m_grantedRootKey) return true;
    m_enabled = false;
    ++m_epoch;
    persistGrant(false, root);
    return false;
}

ReadStatus ReadFacade::getStatus() {
    ReadStatus status;
    status.accessEnabled = refreshGrantForCurrentRoot();
    status.runtimeEpoch = m_epoch;
    const RootIdentity root = currentRoot();
    if (root.valid) {
        status.libraryId = QString::fromLatin1(digest((root.configuredPath + root.key()).toUtf8()).toHex());
        status.libraryName = QFileInfo(root.configuredPath).fileName();
    }
    const auto indexed = m_controller.indexSyncStatus();
    switch (indexed.state) {
    case hn::core::IndexSyncState::NotStarted: status.indexState = QStringLiteral("not_started"); break;
    case hn::core::IndexSyncState::Syncing: status.indexState = QStringLiteral("syncing"); break;
    case hn::core::IndexSyncState::Ready: status.indexState = QStringLiteral("ready"); break;
    case hn::core::IndexSyncState::Unavailable: status.indexState = QStringLiteral("unavailable"); break;
    }
    if (!indexed.error.isEmpty()) status.indexDetail = QStringLiteral("The search index could not be prepared. Try rebuilding it in Settings.");
    if (m_controller.hasIndex() && !m_controller.repo().libraryWatchComplete()) {
        status.indexState = QStringLiteral("unavailable");
        status.indexDetail = QStringLiteral("Library change tracking is unavailable; restart the app after restoring file-watch capacity.");
    }
    return status;
}

ReadError ReadFacade::validateNotePath(const QString &relativePath) {
    if (!refreshGrantForCurrentRoot()) return ReadError::Disabled;
    QByteArray encoded;
    if (!validRelativePath(relativePath, &encoded)) return ReadError::InvalidPath;
    if (!relativePath.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) return ReadError::NotMarkdown;
    const RootIdentity root = currentRoot();
    if (!root.valid || root.key() != m_grantedRootKey || root.configuredPath != m_grantedConfiguredPath)
        return ReadError::LibraryChanged;
    return readBeneathRoot(root.canonicalPath, root.device, root.inode, encoded, nullptr, nullptr);
}

ReadError ReadFacade::setReadAccessEnabled(bool enabled) {
    if (!enabled) {
        m_enabled = false; // revoke in memory before attempting persistence
        ++m_epoch;
        const RootIdentity root = currentRoot();
        return persistGrant(false, root) ? ReadError::None : ReadError::PersistenceFailure;
    }
    const RootIdentity root = currentRoot();
    if (!root.valid) { m_enabled = false; ++m_epoch; return ReadError::LibraryChanged; }
    m_enabled = false;
    ++m_epoch;
    if (!persistGrant(true, root)) return ReadError::PersistenceFailure;
    m_grantedConfiguredPath = root.configuredPath;
    m_grantedRootKey = root.key();
    m_enabled = true;
    return ReadError::None;
}

ReadResult ReadFacade::fail(ReadError error, const QString &detail) const {
    ReadResult result;
    result.error = error;
    result.detail = detail;
    return result;
}

QByteArray ReadFacade::tokenFor(const ReadSnapshot &snapshot, const QByteArray &externalDigest) const {
    QByteArray material;
    addField(material, m_instanceNonce);
    addField(material, QByteArray::number(m_epoch));
    addField(material, m_grantedConfiguredPath.toUtf8());
    addField(material, m_grantedRootKey.toUtf8());
    addField(material, snapshot.relativePath.toUtf8());
    addField(material, sourceName(snapshot.source));
    addField(material, stateName(snapshot.state));
    addField(material, digest(snapshot.bytes));
    addField(material, externalDigest);
    return digest(material).toHex();
}

ReadResult ReadFacade::readNote(const QString &relativePath) {
    if (!refreshGrantForCurrentRoot()) return fail(ReadError::Disabled);
    QByteArray encodedPath;
    if (!validRelativePath(relativePath, &encodedPath)) return fail(ReadError::InvalidPath);
    if (!relativePath.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive)) return fail(ReadError::NotMarkdown);

    ReadSnapshot snapshot;
    snapshot.relativePath = relativePath;
    const RootIdentity root = currentRoot();
    if (!root.valid || root.key() != m_grantedRootKey || root.configuredPath != m_grantedConfiguredPath) {
        refreshGrantForCurrentRoot();
        return fail(ReadError::LibraryChanged);
    }
    QByteArray validatedDiskBytes;
    QString pathDetail;
    const ReadError containment = readBeneathRoot(root.canonicalPath, root.device, root.inode,
                                                  encodedPath, &validatedDiskBytes, &pathDetail);
    if (containment != ReadError::None) return fail(containment, pathDetail);
    QByteArray externalDigest;
    if (NoteSession *session = m_controller.session(relativePath)) {
        snapshot.source = ReadSnapshot::Source::OpenSession;
        snapshot.state = saveState(session->state());
        snapshot.bytes = session->editor()->toMarkdownBytes();
        externalDigest = digest(session->externalBytes());
        if (snapshot.bytes.size() > kMaxNoteBytes) return fail(ReadError::TooLarge);
    } else {
        snapshot.source = ReadSnapshot::Source::Disk;
        snapshot.bytes = std::move(validatedDiskBytes);
    }

    // A settings switch or grant revocation can occur while the bounded read is in progress.
    if (!refreshGrantForCurrentRoot()) return fail(ReadError::Disabled);
    snapshot.token = tokenFor(snapshot, externalDigest);
    ReadResult result;
    result.ok = true;
    result.snapshot = std::move(snapshot);
    return result;
}

} // namespace hn::app
