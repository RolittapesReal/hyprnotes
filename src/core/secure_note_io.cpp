#include "hn/core/secure_note_io.h"

#include "hn/core/fs_util.h"
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QStringList>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace hn::core {
namespace {
constexpr qsizetype kMaxSnapshotBytes = 1024 * 1024;
struct Fd {
    int value = -1;
    Fd() = default;
    explicit Fd(int fd) : value(fd) {}
    ~Fd() { if (value >= 0) ::close(value); }
    Fd(Fd &&o) noexcept : value(o.value) { o.value = -1; }
    Fd &operator=(Fd &&o) noexcept { if (this != &o) { if (value >= 0) ::close(value); value = o.value; o.value = -1; } return *this; }
    Fd(const Fd &) = delete;
    Fd &operator=(const Fd &) = delete;
};
struct Parent { Fd fd; QByteArray name; struct stat identity{}; };

QString systemError(const char *what) { return QString::fromLocal8Bit(what) + ": " + QString::fromLocal8Bit(strerror(errno)); }
QByteArray sha256(const QByteArray &bytes) { return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256); }
QByteArray idFor(const struct stat &st) { return QByteArray::number(quint64(st.st_dev)) + ':' + QByteArray::number(quint64(st.st_ino)); }
bool sameIdentity(const struct stat &a, const struct stat &b) { return a.st_dev == b.st_dev && a.st_ino == b.st_ino; }

bool validateRel(const QString &rel, QString *err) {
    if (rel.isEmpty() || QDir::isAbsolutePath(rel) || rel.contains(QChar(u'\0'))) { if (err) *err = "invalid relative path"; return false; }
    const auto parts = rel.split('/', Qt::KeepEmptyParts);
    for (const QString &part : parts) if (part.isEmpty() || part == "." || part == "..") { if (err) *err = "invalid path component"; return false; }
    return true;
}

bool openRoot(const SecureRootIdentity &root, Fd *fd, QString *err) {
    if (!root.valid || root.canonicalPath.isEmpty()) { if (err) *err = "library root identity unavailable"; return false; }
    const QByteArray path = QFile::encodeName(root.canonicalPath);
    int raw = ::open(path.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (raw < 0) { if (err) *err = systemError("cannot open library root"); return false; }
    Fd opened(raw);
    struct stat st{};
    if (::fstat(opened.value, &st) != 0 || quint64(st.st_dev) != root.device || quint64(st.st_ino) != root.inode) {
        if (err) *err = "library root identity changed";
        return false;
    }
    *fd = std::move(opened);
    return true;
}

bool walkParent(const SecureRootIdentity &root, const QString &rel, Parent *out, QString *err) {
    if (!validateRel(rel, err)) return false;
    Fd current;
    if (!openRoot(root, &current, err)) return false;
    const QStringList parts = rel.split('/');
    for (qsizetype i = 0; i + 1 < parts.size(); ++i) {
        const QByteArray part = QFile::encodeName(parts[i]);
        int next = ::openat(current.value, part.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0) { if (err) *err = systemError("unsafe or missing directory component"); return false; }
        current = Fd(next);
    }
    if (::fstat(current.value, &out->identity) != 0) { if (err) *err = systemError("cannot inspect parent directory"); return false; }
    out->name = QFile::encodeName(parts.last());
    out->fd = std::move(current);
    return true;
}

bool parentStillBound(const SecureRootIdentity &root, const QString &rel, const Parent &held) {
    Parent fresh;
    if (!walkParent(root, rel, &fresh, nullptr)) return false;
    return sameIdentity(fresh.identity, held.identity);
}

bool readAt(int parent, const QByteArray &name, SecureFileSnapshot *out, QString *err) {
    struct stat linkStat{};
    if (::fstatat(parent, name.constData(), &linkStat, AT_SYMLINK_NOFOLLOW) != 0) {
        if (err) *err = errno == ENOENT ? "target missing" : systemError("cannot inspect target");
        return false;
    }
    if (!S_ISREG(linkStat.st_mode)) { if (err) *err = "target is not a regular file"; return false; }
    Fd file(::openat(parent, name.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (file.value < 0) { if (err) *err = systemError("cannot open target"); return false; }
    struct stat before{};
    if (::fstat(file.value, &before) != 0 || !sameIdentity(linkStat, before) || !S_ISREG(before.st_mode)) { if (err) *err = "target changed while opening"; return false; }
    if (before.st_size < 0 || before.st_size > kMaxSnapshotBytes) { if (err) *err = "target exceeds 1 MiB limit"; return false; }
    QByteArray bytes;
    bytes.reserve(qsizetype(before.st_size));
    char buf[16384];
    for (;;) {
        ssize_t n = ::read(file.value, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { if (err) *err = systemError("cannot read target"); return false; }
        if (n == 0) break;
        if (bytes.size() + n > kMaxSnapshotBytes) { if (err) *err = "target exceeds 1 MiB limit"; return false; }
        bytes.append(buf, qsizetype(n));
    }
    struct stat after{};
    if (::fstat(file.value, &after) != 0 || !sameIdentity(before, after) || before.st_size != after.st_size
        || before.st_mtim.tv_sec != after.st_mtim.tv_sec || before.st_mtim.tv_nsec != after.st_mtim.tv_nsec
        || before.st_ctim.tv_sec != after.st_ctim.tv_sec || before.st_ctim.tv_nsec != after.st_ctim.tv_nsec) {
        if (err) *err = "target changed while reading";
        return false;
    }
    out->bytes = std::move(bytes);
    out->fileId = idFor(after);
    out->sha256 = sha256(out->bytes);
    return true;
}

bool tempStillPinned(int parent, const QByteArray &name, const struct stat &identity,
                     const QByteArray &expectedBytes) {
    struct stat now{};
    if (::fstatat(parent, name.constData(), &now, AT_SYMLINK_NOFOLLOW) != 0
        || !S_ISREG(now.st_mode) || !sameIdentity(now, identity)) return false;
    SecureFileSnapshot snapshot;
    return readAt(parent, name, &snapshot, nullptr)
        && snapshot.fileId == idFor(identity) && snapshot.bytes == expectedBytes;
}

bool writeAll(int fd, const QByteArray &bytes) {
    qsizetype offset = 0;
    while (offset < bytes.size()) {
        ssize_t n = ::write(fd, bytes.constData() + offset, size_t(bytes.size() - offset));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        offset += qsizetype(n);
    }
    return true;
}

int renameAt2(int oldDir, const char *oldName, int newDir, const char *newName, unsigned flags) {
#ifdef SYS_renameat2
    return int(::syscall(SYS_renameat2, oldDir, oldName, newDir, newName, flags));
#else
    Q_UNUSED(oldDir); Q_UNUSED(oldName); Q_UNUSED(newDir); Q_UNUSED(newName); Q_UNUSED(flags);
    errno = ENOSYS;
    return -1;
#endif
}

QByteArray retainConflictSibling(int parent, const QByteArray &temp) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        const QByteArray sidecar = ".hn-conflict." + QByteArray::number(QRandomGenerator::system()->generate64(), 16);
        if (renameAt2(parent, temp.constData(), parent, sidecar.constData(), 1 /* RENAME_NOREPLACE */) == 0) {
            ::fsync(parent);
            return sidecar;
        }
        if (errno == EEXIST) continue;
        // A hard link preserves both regular files and symlinks without following them.
        if (::linkat(parent, temp.constData(), parent, sidecar.constData(), 0) == 0) {
            if (::fsync(parent) == 0) {
                ::unlinkat(parent, temp.constData(), 0);
                ::fsync(parent);
                return sidecar;
            }
            ::unlinkat(parent, sidecar.constData(), 0);
            return {};
        }
        return {};
    }
    return {};
}
}

bool captureSecureRoot(const QString &root, SecureRootIdentity *identity, QString *error) {
    if (!identity) { if (error) *error = "invalid identity output"; return false; }
    const QString canonical = QFileInfo(root).canonicalFilePath();
    if (canonical.isEmpty()) { if (error) *error = "library root is missing"; return false; }
    const QByteArray path = QFile::encodeName(canonical);
    Fd fd(::open(path.constData(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
    struct stat st{};
    if (fd.value < 0 || ::fstat(fd.value, &st) != 0) { if (error) *error = systemError("cannot open library root"); return false; }
    identity->canonicalPath = canonical;
    identity->device = quint64(st.st_dev);
    identity->inode = quint64(st.st_ino);
    identity->valid = true;
    return true;
}

bool readSecureSnapshot(const SecureRootIdentity &root, const QString &relativePath,
                        SecureFileSnapshot *snapshot, QString *error) {
    if (!snapshot) { if (error) *error = "invalid snapshot output"; return false; }
    Parent parent;
    if (!walkParent(root, relativePath, &parent, error)) return false;
    SecureFileSnapshot value;
    if (!readAt(parent.fd.value, parent.name, &value, error)) return false;
    *snapshot = std::move(value);
    return true;
}

SecureWriteResult writeSecureConditional(const SecureRootIdentity &root, const QString &relativePath,
                                         const QByteArray &bytes, const QByteArray &expectedFileId,
                                         const QByteArray &expectedSha256,
                                         const std::shared_ptr<std::atomic_bool> &permit) {
    SecureWriteResult result;
    if (bytes.size() > kMaxSnapshotBytes) { result.kind = SecureWriteKind::IoError; result.detail = "content exceeds 1 MiB limit"; return result; }
    Parent parent;
    QString error;
    if (!walkParent(root, relativePath, &parent, &error)) {
        result.kind = error == "invalid relative path" || error == "invalid path component" ? SecureWriteKind::InvalidPath : SecureWriteKind::UnsafePath;
        result.detail = error;
        return result;
    }
    SecureFileSnapshot before;
    const bool exists = readAt(parent.fd.value, parent.name, &before, &error);
    if (!exists && error != "target missing") { result.kind = SecureWriteKind::UnsafePath; result.detail = error; return result; }
    if (expectedFileId.isEmpty() != expectedSha256.isEmpty()) { result.kind = SecureWriteKind::InvalidPath; result.detail = "incomplete expected snapshot"; return result; }
    if (expectedFileId.isEmpty() ? exists : (!exists || before.fileId != expectedFileId || before.sha256 != expectedSha256)) {
        result.kind = exists ? SecureWriteKind::Conflict : SecureWriteKind::Missing;
        result.actualBytes = before.bytes; result.actualFileId = before.fileId; result.actualSha256 = before.sha256;
        result.detail = exists ? "target snapshot changed" : "target missing";
        return result;
    }

    const QByteArray temp = "." + parent.name + ".hn-tmp." + QByteArray::number(::getpid()) + "."
        + QByteArray::number(QRandomGenerator::system()->generate64(), 16);
    Fd tmp(::openat(parent.fd.value, temp.constData(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, exists ? 0600 : 0600));
    if (tmp.value < 0) { result.kind = SecureWriteKind::IoError; result.detail = systemError("cannot create sibling temp"); return result; }
    bool tempExists = true;
    auto cleanup = [&] { if (tempExists) ::unlinkat(parent.fd.value, temp.constData(), 0); };
    if (!writeAll(tmp.value, bytes)) {
        result.kind = SecureWriteKind::IoError; result.detail = systemError("cannot write durable temp"); cleanup(); return result;
    }
    struct stat tempIdentity{};
    if (::fstat(tmp.value, &tempIdentity) != 0) { result.kind = SecureWriteKind::IoError; result.detail = systemError("cannot inspect durable temp"); cleanup(); return result; }
    if (exists) {
        struct stat old{};
        if (::fstatat(parent.fd.value, parent.name.constData(), &old, AT_SYMLINK_NOFOLLOW) != 0) {
            result.kind = SecureWriteKind::IoError; result.detail = systemError("cannot inspect target permissions"); cleanup(); return result;
        }
        if (!S_ISREG(old.st_mode)) { result.kind = SecureWriteKind::UnsafePath; result.detail = "target is not a regular file"; cleanup(); return result; }
        if (::fchmod(tmp.value, old.st_mode & 0777) != 0) { result.kind = SecureWriteKind::IoError; result.detail = systemError("cannot preserve target permissions"); cleanup(); return result; }
    }
    if (::fsync(tmp.value) != 0) { result.kind = SecureWriteKind::IoError; result.detail = systemError("cannot sync durable temp"); cleanup(); return result; }
    if (::fsync(parent.fd.value) != 0) { result.kind = SecureWriteKind::IoError; result.detail = systemError("cannot sync parent directory"); cleanup(); return result; }
    tmp = Fd{};
    const QString absPath = root.canonicalPath + '/' + relativePath;
    if (auto &hook = beforeRenameHook()) hook(absPath);
    if (!parentStillBound(root, relativePath, parent)) { result.kind = SecureWriteKind::UnsafePath; result.detail = "parent directory identity changed"; cleanup(); return result; }
    if (!tempStillPinned(parent.fd.value, temp, tempIdentity, bytes)) {
        result.kind = SecureWriteKind::UnsafePath;
        result.detail = "durable sibling temp changed before replacement";
        cleanup();
        return result;
    }
    if (permit && !permit->load()) { result.kind = SecureWriteKind::Refused; result.detail = "write permit expired"; cleanup(); return result; }
    if (expectedFileId.isEmpty()) {
        if (renameAt2(parent.fd.value, temp.constData(), parent.fd.value, parent.name.constData(), 1 /* RENAME_NOREPLACE */) != 0) {
            result.kind = errno == EEXIST ? SecureWriteKind::Conflict : SecureWriteKind::IoError;
            result.detail = systemError("secure no-replace rename unsupported or failed");
            if (errno == EEXIST) {
                SecureFileSnapshot current;
                if (readAt(parent.fd.value, parent.name, &current, nullptr)) { result.actualBytes = current.bytes; result.actualFileId = current.fileId; result.actualSha256 = current.sha256; }
            }
            cleanup(); return result;
        }
        if (!tempStillPinned(parent.fd.value, parent.name, tempIdentity, bytes)) {
            result.kind = SecureWriteKind::IoError;
            result.detail = "created entry did not match the durable temp";
            tempExists = false;
            return result;
        }
    } else {
        if (renameAt2(parent.fd.value, temp.constData(), parent.fd.value, parent.name.constData(), 2 /* RENAME_EXCHANGE */) != 0) {
            result.kind = errno == ENOENT ? SecureWriteKind::Missing : SecureWriteKind::IoError;
            result.detail = systemError("secure exchange rename unsupported or failed"); cleanup(); return result;
        }
        tempExists = true;
        if (auto &hook = afterExchangeHook()) hook(absPath);
        if (!tempStillPinned(parent.fd.value, parent.name, tempIdentity, bytes)) {
            // A writer replaced the target after exchange. Keep that newer target in
            // place; the displaced version is retained under an unswept conflict name.
            SecureFileSnapshot currentTarget;
            const bool haveCurrentTarget = readAt(parent.fd.value, parent.name, &currentTarget, &error);
            SecureFileSnapshot displaced;
            const bool haveDisplaced = readAt(parent.fd.value, temp, &displaced, nullptr);
            result.kind = haveCurrentTarget ? SecureWriteKind::Conflict : SecureWriteKind::UnsafePath;
            result.actualBytes = currentTarget.bytes;
            result.actualFileId = currentTarget.fileId;
            result.actualSha256 = currentTarget.sha256;
            if (!haveDisplaced || displaced.fileId != expectedFileId || displaced.sha256 != expectedSha256) {
                const QByteArray sidecar = retainConflictSibling(parent.fd.value, temp);
                if (!sidecar.isEmpty()) {
                    tempExists = false;
                    result.detail = "displaced version retained as " + QString::fromUtf8(sidecar);
                } else {
                    tempExists = false; // never unlink an unauthenticated displaced version
                    result.detail = "displaced version remains in sibling temp " + QString::fromUtf8(temp);
                }
            } else {
                result.detail = "replacement entry changed after exchange";
                cleanup(); // this is the authenticated baseline, also present in recovery
            }
            return result;
        }
        SecureFileSnapshot swapped;
        const bool haveSwapped = readAt(parent.fd.value, temp, &swapped, &error);
        if (!haveSwapped || swapped.fileId != expectedFileId || swapped.sha256 != expectedSha256) {
            const bool restored = renameAt2(parent.fd.value, temp.constData(), parent.fd.value, parent.name.constData(), 2 /* RENAME_EXCHANGE */) == 0;
            result.kind = haveSwapped ? SecureWriteKind::Conflict : SecureWriteKind::UnsafePath;
            result.actualBytes = swapped.bytes;
            result.actualFileId = swapped.fileId;
            result.actualSha256 = swapped.sha256;
            if (!restored) {
                const QByteArray sidecar = retainConflictSibling(parent.fd.value, temp);
                tempExists = false;
                result.detail = sidecar.isEmpty()
                    ? "rollback failed; displaced bytes remain in sibling temp " + QString::fromUtf8(temp)
                    : "rollback failed; displaced bytes retained as " + QString::fromUtf8(sidecar);
                return result;
            }

            struct stat tempNow{};
            const bool tempIsOurs = ::fstatat(parent.fd.value, temp.constData(), &tempNow, AT_SYMLINK_NOFOLLOW) == 0
                && sameIdentity(tempIdentity, tempNow);
            if (tempIsOurs) {
                result.detail = "target changed at replacement boundary";
                cleanup(); // the displaced entry is our authenticated temp
                return result;
            }

            // A newer external version arrived during rollback and is now at temp.
            SecureFileSnapshot later;
            if (!readAt(parent.fd.value, temp, &later, nullptr)) {
                const QByteArray sidecar = retainConflictSibling(parent.fd.value, temp);
                tempExists = false;
                result.kind = SecureWriteKind::UnsafePath;
                result.detail = sidecar.isEmpty()
                    ? "rollback preserved an unreadable external entry in sibling temp " + QString::fromUtf8(temp)
                    : "rollback preserved an unreadable external entry as " + QString::fromUtf8(sidecar);
                return result;
            }
            result.actualBytes = later.bytes;
            result.actualFileId = later.fileId;
            result.actualSha256 = later.sha256;
            if (renameAt2(parent.fd.value, temp.constData(), parent.fd.value, parent.name.constData(), 2 /* RENAME_EXCHANGE */) == 0) {
                SecureFileSnapshot displacedAgain;
                const bool knownBaseline = readAt(parent.fd.value, temp, &displacedAgain, nullptr)
                    && displacedAgain.fileId == expectedFileId && displacedAgain.sha256 == expectedSha256;
                if (knownBaseline) cleanup();
                else {
                    const QByteArray sidecar = retainConflictSibling(parent.fd.value, temp);
                    tempExists = false;
                    if (!sidecar.isEmpty()) result.detail = "later external version restored; displaced version retained as " + QString::fromUtf8(sidecar);
                    else result.detail = "later external version restored; displaced version remains in sibling temp " + QString::fromUtf8(temp);
                }
            } else {
                const QByteArray sidecar = retainConflictSibling(parent.fd.value, temp);
                tempExists = false;
                result.detail = sidecar.isEmpty()
                    ? "later external version retained in sibling temp " + QString::fromUtf8(temp)
                    : "later external version retained as " + QString::fromUtf8(sidecar);
            }
            return result;
        }
        result.actualBytes = swapped.bytes;
        result.actualFileId = swapped.fileId;
        result.actualSha256 = swapped.sha256;
    }
    tempExists = !expectedFileId.isEmpty();
    if (::fsync(parent.fd.value) != 0) { result.kind = SecureWriteKind::IoError; result.detail = systemError("cannot sync committed directory"); cleanup(); return result; }
    cleanup();
    result.kind = SecureWriteKind::Saved;
    result.actualSha256 = sha256(bytes);
    result.committedFileId = idFor(tempIdentity);
    result.committedSha256 = result.actualSha256;
    return result;
}

SecureWriteResult createSecureExclusive(const SecureRootIdentity &root, const QString &relativePath,
                                        const QByteArray &bytes, const std::shared_ptr<std::atomic_bool> &permit) {
    return writeSecureConditional(root, relativePath, bytes, {}, {}, permit);
}

bool renameSecureFile(const SecureRootIdentity &root, const QString &oldRelativePath,
                      const QString &newRelativePath, QString *error) {
    Parent from, to;
    if (!walkParent(root, oldRelativePath, &from, error) || !walkParent(root, newRelativePath, &to, error)) return false;
    SecureFileSnapshot source, dest;
    if (!readAt(from.fd.value, from.name, &source, error)) return false;
    QString destError;
    if (readAt(to.fd.value, to.name, &dest, &destError)) { if (error) *error = "destination already exists"; return false; }
    if (destError != "target missing") { if (error) *error = destError; return false; }
    if (!parentStillBound(root, oldRelativePath, from) || !parentStillBound(root, newRelativePath, to)) {
        if (error) *error = "parent directory identity changed";
        return false;
    }
    if (renameAt2(from.fd.value, from.name.constData(), to.fd.value, to.name.constData(), 1 /* RENAME_NOREPLACE */) != 0) {
        if (error) *error = systemError("secure rename failed");
        return false;
    }
    SecureFileSnapshot moved;
    const bool intact = readAt(to.fd.value, to.name, &moved, error)
        && moved.fileId == source.fileId && moved.sha256 == source.sha256;
    if (::fsync(from.fd.value) != 0 || ::fsync(to.fd.value) != 0) {
        if (error) *error = systemError("cannot sync renamed note");
        return false;
    }
    if (!intact || !parentStillBound(root, newRelativePath, to)) {
        if (error && error->isEmpty()) *error = "renamed note changed during move";
        return false;
    }
    return true;
}

} // namespace hn::core
