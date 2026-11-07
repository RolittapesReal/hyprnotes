#include "hn/core/recovery_store.h"
#include "hn/core/fs_util.h"
#include <QDir>
#include <QDirIterator>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonObject>
#include <cerrno>
#include <deque>
#include <fcntl.h>
#include <mutex>
#include <sys/stat.h>
#include <unistd.h>

namespace hn::core {

struct RecoveryStore::Hist {
    std::mutex mu;
    bool scanned = false;
    qint64 total = 0;
    std::deque<std::pair<QString, qint64>> entries; // oldest first (directory name under resolved/, bytes); a full path per entry cost ~4x the memory
};

RecoveryStore::RecoveryStore(QString dir, qint64 cap) : m_hist(std::make_shared<Hist>()), m_dir(std::move(dir)), m_cap(cap) {}

static qint64 dirBytes(const QString &d);

QString RecoveryStore::entryDir(const QString &root, const QString &rel) const {
    return m_dir + "/unresolved/" + contentHash((root + QChar(0) + rel).toUtf8()).toHex();
}

bool RecoveryStore::writePending(const QString &root, const QString &rel, const QByteArray &local,
                                 const QByteArray *prev, quint64 baseRev, QString *err) const {
    QString d = entryDir(root, rel);
    if (!QDir().mkpath(d)) { if (err) *err = "cannot create " + d; return false; }
    bool conflict = false;
    QFile old(d + "/meta.json");
    if (old.open(QIODevice::ReadOnly)) conflict = QJsonDocument::fromJson(old.readAll()).object()["conflict"].toBool();
    QJsonObject m{{"root", root}, {"rel", rel}, {"baseRevision", qint64(baseRev)}, {"hadDisk", prev != nullptr},
                  {"conflict", conflict}, {"time", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)}};
    // Order matters for crash safety: payload first, meta last.
    if (!atomicWrite(d + "/local", local, err)) return false;
    if (prev) { if (!atomicWrite(d + "/disk", *prev, err)) return false; }
    else QFile::remove(d + "/disk");
    return atomicWrite(d + "/meta.json", QJsonDocument(m).toJson(QJsonDocument::Compact), err);
}

bool RecoveryStore::writeExternal(const QString &root, const QString &rel, const QByteArray &ext, QString *err) const {
    QString d = entryDir(root, rel);
    if (!QDir().mkpath(d)) { if (err) *err = "cannot create " + d; return false; }
    if (!atomicWrite(d + "/external", ext, err)) return false;
    QFile f(d + "/meta.json");
    QJsonObject m;
    if (f.open(QIODevice::ReadOnly)) m = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    m["conflict"] = true;
    return atomicWrite(d + "/meta.json", QJsonDocument(m).toJson(QJsonDocument::Compact), err);
}

void RecoveryStore::resolve(const QString &root, const QString &rel) const {
    QString d = entryDir(root, rel);
    if (!QFileInfo::exists(d)) return;
    QDir().mkpath(m_dir + "/resolved");
    QString base = m_dir + "/resolved/" + QString::number(QDateTime::currentMSecsSinceEpoch()) + "-" + QFileInfo(d).fileName();
    QString target = base;
    for (int i = 1; QFileInfo::exists(target); ++i) target = base + "." + QString::number(i);
    if (!QDir().rename(d, target)) { QDir(d).removeRecursively(); return; } // never leave a stale unresolved entry
    {
        const qint64 n = dirBytes(target);
        std::lock_guard g(m_hist->mu);
        if (m_hist->scanned) { m_hist->entries.emplace_back(QFileInfo(target).fileName(), n); m_hist->total += n; }
    }
    prune();
}

static bool parseRecoveryMetadata(const QByteArray &bytes, const QString &root, const QString &rel,
                                  RecoveryEntry *entry, QString *err) {
    QJsonParseError parse;
    const auto doc = QJsonDocument::fromJson(bytes, &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()) {
        if (err) *err = "invalid recovery metadata";
        return false;
    }
    const QJsonObject m = doc.object();
    const QString metadataRoot = m.value("root").toString();
    const QString metadataRel = m.value("rel").toString();
    if (metadataRel.isEmpty() || (!root.isEmpty() && metadataRoot != root) || (!rel.isEmpty() && metadataRel != rel)) {
        if (err) *err = "recovery metadata identity mismatch";
        return false;
    }
    entry->root = metadataRoot;
    entry->relPath = metadataRel;
    entry->baseRevision = quint64(m.value("baseRevision").toInteger());
    entry->conflict = m.value("conflict").toBool();
    entry->hadDisk = m.value("hadDisk").toBool();
    entry->time = QDateTime::fromString(m.value("time").toString(), Qt::ISODateWithMs);
    return true;
}

static bool readBoundedRegularFile(const QString &path, qint64 limit, QByteArray *bytes, QString *err) {
    const QByteArray nativePath = QFile::encodeName(path);
    const int fd = ::open(nativePath.constData(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        if (err) *err = "cannot open bounded recovery file";
        return false;
    }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size > limit) {
        ::close(fd);
        if (err) *err = "recovery file is not regular or exceeds its read limit";
        return false;
    }
    QByteArray value;
    value.reserve(int(st.st_size));
    char buffer[16 * 1024];
    while (value.size() <= limit) {
        const qint64 remaining = limit + 1 - value.size();
        const size_t amount = size_t(qMin<qint64>(qint64(sizeof(buffer)), remaining));
        const ssize_t count = ::read(fd, buffer, amount);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) {
            ::close(fd);
            if (err) *err = "cannot read bounded recovery file";
            return false;
        }
        if (count == 0) break;
        value.append(buffer, int(count));
    }
    ::close(fd);
    if (value.size() > limit) {
        if (err) *err = "recovery file exceeds its read limit";
        return false;
    }
    *bytes = std::move(value);
    return true;
}

QList<RecoveryEntry> RecoveryStore::unresolved(const QString &root) const {
    QList<RecoveryEntry> out;
    const auto dirs = QDir(m_dir + "/unresolved").entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto &di : dirs) {
        QFile mf(di.filePath() + "/meta.json");
        if (!mf.open(QIODevice::ReadOnly)) continue; // incomplete write: payload exists but no meta
        RecoveryEntry e;
        if (!parseRecoveryMetadata(mf.readAll(), root, {}, &e, nullptr)) continue;
        QString err;
        if (!readAll(di.filePath() + "/local", &e.local, &err)) continue;
        readAll(di.filePath() + "/disk", &e.previousDisk, &err);
        e.externalAvailable = readAll(di.filePath() + "/external", &e.external, &err);
        out.append(e);
    }
    return out;
}

bool RecoveryStore::readUnresolved(const QString &root, const QString &rel, RecoveryEntry *entry,
                                   bool *exists, QString *err) const {
    constexpr qint64 kMaxRecoveryPayload = 1024 * 1024;
    if (exists) *exists = false;
    if (!entry || root.isEmpty() || rel.isEmpty()) { if (err) *err = "invalid recovery lookup"; return false; }
    const QString dir = entryDir(root, rel);
    const QFileInfo dirInfo(dir);
    if (dirInfo.isSymLink()) { if (err) *err = "unsafe unresolved recovery entry"; return false; }
    if (!dirInfo.exists()) return true;
    if (!dirInfo.isDir()) { if (err) *err = "unsafe unresolved recovery entry"; return false; }
    if (exists) *exists = true;
    QByteArray metaBytes;
    if (!readBoundedRegularFile(dir + "/meta.json", 64 * 1024, &metaBytes, err)) return false;
    RecoveryEntry value;
    if (!parseRecoveryMetadata(metaBytes, root, rel, &value, err)) return false;
    auto readPayload = [err](const QString &path, QByteArray *bytes, bool required) {
        const QByteArray nativePath = QFile::encodeName(path);
        struct stat pathStat{};
        if (::lstat(nativePath.constData(), &pathStat) != 0) {
            if (errno == ENOENT && !required) return true;
            if (err) *err = "cannot inspect recovery payload";
            return false;
        }
        return readBoundedRegularFile(path, kMaxRecoveryPayload, bytes, err);
    };
    if (!readPayload(dir + "/local", &value.local, true)
        || (value.hadDisk && !readPayload(dir + "/disk", &value.previousDisk, true))) return false;
    if (!value.hadDisk && !readPayload(dir + "/disk", &value.previousDisk, false)) return false;
    value.externalAvailable = QFileInfo(dir + "/external").exists();
    if (!readPayload(dir + "/external", &value.external, false)) return false;
    *entry = std::move(value);
    if (err) err->clear();
    return true;
}

static qint64 dirBytes(const QString &d) {
    qint64 n = 0;
    QDirIterator it(d, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) { it.next(); n += it.fileInfo().size(); }
    return n;
}

size_t RecoveryStore::historyEntries() const { std::lock_guard g(m_hist->mu); return m_hist->entries.size(); }

qint64 RecoveryStore::resolvedBytes() const { return dirBytes(m_dir + "/resolved"); }

void RecoveryStore::prune() const {
    std::lock_guard g(m_hist->mu);
    Hist &h = *m_hist;
    if (!h.scanned) { // first use: one full walk. Names start with the epoch msec, so Name order == oldest first.
        h.total = 0;
        for (const auto &d : QDir(m_dir + "/resolved").entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            h.entries.emplace_back(d.fileName(), dirBytes(d.filePath()));
            h.total += h.entries.back().second;
        }
        h.scanned = true;
    }
    // Evict oldest first beyond the byte cap and beyond the entry cap: tiny entries would otherwise cost more memory and directories
    // than bytes (64 MiB of 100-byte saves is 600k directories).
    while (!h.entries.empty() && (h.total > m_cap || h.entries.size() > kMaxHistoryEntries)) {
        QDir(m_dir + "/resolved/" + h.entries.front().first).removeRecursively();
        h.total -= h.entries.front().second;
        h.entries.pop_front();
    }
}

} // namespace hn::core
