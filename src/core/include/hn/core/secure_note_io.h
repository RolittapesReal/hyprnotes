#pragma once

#include <QByteArray>
#include <QString>
#include <memory>
#include <atomic>

namespace hn::core {

struct SecureRootIdentity {
    QString canonicalPath;
    quint64 device = 0;
    quint64 inode = 0;
    bool valid = false;
};

struct SecureFileSnapshot {
    QByteArray bytes;
    QByteArray fileId;
    QByteArray sha256;
};

enum class SecureWriteKind { Saved, Conflict, Missing, InvalidPath, UnsafePath, IoError, Refused, Exists };
struct SecureWriteResult {
    SecureWriteKind kind = SecureWriteKind::IoError;
    QByteArray actualBytes;
    QByteArray actualFileId;
    QByteArray actualSha256;
    QByteArray committedFileId;
    QByteArray committedSha256;
    QString detail;
};

bool captureSecureRoot(const QString &root, SecureRootIdentity *identity, QString *error = nullptr);
bool readSecureSnapshot(const SecureRootIdentity &root, const QString &relativePath,
                        SecureFileSnapshot *snapshot, QString *error = nullptr);
SecureWriteResult writeSecureConditional(const SecureRootIdentity &root, const QString &relativePath,
                                         const QByteArray &bytes, const QByteArray &expectedFileId,
                                         const QByteArray &expectedSha256,
                                         const std::shared_ptr<std::atomic_bool> &permit = {});
SecureWriteResult createSecureExclusive(const SecureRootIdentity &root, const QString &relativePath,
                                        const QByteArray &bytes,
                                        const std::shared_ptr<std::atomic_bool> &permit = {});
bool renameSecureFile(const SecureRootIdentity &root, const QString &oldRelativePath,
                      const QString &newRelativePath, QString *error = nullptr);

} // namespace hn::core
