#include "write_facade.h"

#include "controller.h"
#include "note_session.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QPointer>
#include <QCryptographicHash>
#include <QMessageAuthenticationCode>
#include <QRandomGenerator>
#include <cstring>
#include <QTimer>
#include <QUuid>
#include <QJsonObject>
#include <QJsonDocument>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringDecoder>
#include <algorithm>
#include <sys/stat.h>
#include <unistd.h>

namespace hn::app {
namespace {
constexpr int kStoreVersion = 1;
constexpr qint64 kMaxStoreBytes = 64 * 1024;
constexpr qsizetype kMaxReceiptCount = 256;
constexpr qsizetype kMaxReceiptBytes = 1024 * 1024;
constexpr qsizetype kMaxRequestBytes = 65536;
constexpr qsizetype kMaxContentBytes = 1024 * 1024;
constexpr qint64 kReceiptWindowMs = 30 * 60 * 1000;
constexpr int kMaxActiveWrites = 4;

QString normalizedUuid(const QString &value) {
    if (value.size() != 36 || value.at(8) != QLatin1Char('-') || value.at(13) != QLatin1Char('-')
        || value.at(18) != QLatin1Char('-') || value.at(23) != QLatin1Char('-')) return {};
    const QUuid parsed(value);
    if (parsed.isNull()) return {};
    const QString normalized = parsed.toString(QUuid::WithoutBraces).toLower();
    return normalized == value.toLower() ? normalized : QString();
}

bool validUtf8(const QByteArray &bytes) {
    QStringDecoder decoder(QStringDecoder::Utf8,
        QStringDecoder::Flag::Stateless | QStringDecoder::Flag::ConvertInitialBom);
    const QString decoded = decoder.decode(bytes); // Materialize: decode() is otherwise lazy.
    return !decoder.hasError() && decoded.toUtf8() == bytes;
}

bool safeRelative(const QString &path) {
    if (path.startsWith('/') || path.contains('\\') || path.contains(QChar(0)) || path.contains(QChar(0x7f))) return false;
    for (const QChar c : path) if (c.unicode() < 0x20) return false;
    if (path.isEmpty()) return true;
    const auto parts = path.split('/');
    return std::all_of(parts.cbegin(), parts.cend(), [](const QString &part) {
        return !part.isEmpty() && part != QStringLiteral(".") && part != QStringLiteral("..");
    });
}

QString bounded(QString value, qsizetype maxUtf8Bytes = 512) {
    QByteArray bytes = value.toUtf8();
    if (bytes.size() <= maxUtf8Bytes) return value;
    bytes.truncate(maxUtf8Bytes);
    while (!validUtf8(bytes)) bytes.chop(1);
    return QString::fromUtf8(bytes);
}

QString operationTicket(const QString &id, const QString &epoch) { return epoch + QChar(0x1f) + id; }
}

WriteFacade::WriteFacade(AppController &controller, QString grantStorePath, QObject *parent)
    : QObject(parent), m_controller(controller), m_storePath(std::move(grantStorePath)),
      m_epoch(QUuid::createUuid().toString(QUuid::WithoutBraces)) {
    m_receiptClock.start();
    m_clock = [this] { return m_receiptClock.elapsed(); };
    m_windowStarted = now();
    m_revisionKey.resize(32);
    for (int i = 0; i < m_revisionKey.size(); i += int(sizeof(quint32))) {
        const quint32 random = QRandomGenerator::system()->generate();
        std::memcpy(m_revisionKey.data() + i, &random, sizeof(random));
    }
    const QFileInfo info(m_storePath);
    if (!info.exists()) return;
    struct stat st{};
    const QByteArray path = QFile::encodeName(m_storePath);
    if (::lstat(path.constData(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::getuid()
        || (st.st_mode & 0077) != 0 || (st.st_mode & 0400) == 0 || st.st_size < 0 || st.st_size > kMaxStoreBytes) return;
    QFile file(m_storePath);
    if (!file.open(QIODevice::ReadOnly)) return;
    const QByteArray raw = file.read(kMaxStoreBytes + 1);
    if (raw.size() > kMaxStoreBytes) return;
    QJsonParseError parseError{};
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) return;
    const QJsonObject obj = doc.object();
    if (obj.value(QStringLiteral("version")).toInt(-1) != kStoreVersion
        || !obj.value(QStringLiteral("enabled")).isBool() || !obj.value(QStringLiteral("enabled")).toBool()
        || !obj.value(QStringLiteral("libraryId")).isString()) return;
    m_libraryId = obj.value(QStringLiteral("libraryId")).toString();
    m_needsRevokePersistence = true;
    const ReadStatus read = m_controller.m_readFacade->getStatus();
    if (m_libraryId.isEmpty() || !read.accessEnabled || read.libraryId != m_libraryId) {
        m_enabled = true; // retain the old key long enough to retire the stale persisted grant
        if (revoke() == ReadError::PersistenceFailure) {
            QPointer<AppController> controller(&m_controller);
            QTimer::singleShot(0, &m_controller, [controller] {
                if (controller)
                    emit controller->errorOccurred(QStringLiteral("Assistant editing was disabled in memory, but its revocation could not be saved during startup."));
            });
        }
        return;
    }
    m_enabled = true;
    m_permit = std::make_shared<std::atomic_bool>(true);
}

WriteFacade::~WriteFacade() { retireRuntime(); }

bool WriteFacade::persist(bool enabled) {
    const QFileInfo info(m_storePath);
    if (info.exists()) {
        struct stat st{};
        const QByteArray path = QFile::encodeName(m_storePath);
        if (::lstat(path.constData(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::getuid()) return false;
    }
    if (!QDir().mkpath(info.absolutePath())) return false;
    QSaveFile file(m_storePath);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) return false;
    const QJsonObject obj{{QStringLiteral("version"), kStoreVersion},
                          {QStringLiteral("enabled"), enabled},
                          {QStringLiteral("libraryId"), m_libraryId}};
    const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Compact);
    if (bytes.size() > kMaxStoreBytes || file.write(bytes) != bytes.size()
        || !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) || !file.commit()) return false;
    return true;
}

void WriteFacade::retireRuntime() {
    if (m_permit) m_permit->store(false, std::memory_order_release);
    m_permit.reset();
    m_epoch = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_receipts.clear();
    m_receiptBytes = 0;
    m_windowStarted = now();
    m_rotationPending = m_outstanding > 0;
}

void WriteFacade::rotateRuntime() {
    retireRuntime();
    const ReadStatus read = m_controller.m_readFacade->getStatus();
    if (!m_enabled || !read.accessEnabled || read.libraryId.isEmpty() || read.libraryId != m_libraryId) return;
    m_permit = std::make_shared<std::atomic_bool>(true);
}

ReadError WriteFacade::revoke() {
    if (!m_enabled && !m_permit && !m_needsRevokePersistence) return ReadError::None;
    if (m_permit) m_permit->store(false, std::memory_order_release);
    m_permit.reset();
    m_enabled = false;
    retireRuntime();
    if (!persist(false)) { m_needsRevokePersistence = true; return ReadError::PersistenceFailure; }
    m_needsRevokePersistence = false;
    return ReadError::None;
}

WriteStatus WriteFacade::getStatus() {
    const ReadStatus read = m_controller.m_readFacade->getStatus();
    if (!read.accessEnabled || read.libraryId.isEmpty() || (m_enabled && read.libraryId != m_libraryId)) {
        if (m_enabled) {
            if (revoke() == ReadError::PersistenceFailure)
                emit m_controller.errorOccurred(QStringLiteral("Assistant editing was disabled in memory, but its revocation could not be saved because the notes library changed."));
        }
        else if (m_permit) retireRuntime();
        return {false, m_epoch};
    }
    return {m_enabled && bool(m_permit) && m_permit->load(std::memory_order_acquire), m_epoch};
}

ReadError WriteFacade::setWriteAccessEnabled(bool enabled) {
    if (!enabled) {
        if (m_permit) m_permit->store(false, std::memory_order_release);
        m_permit.reset();
        m_enabled = false;
        retireRuntime();
        if (m_libraryId.isEmpty() && !m_needsRevokePersistence) return ReadError::None;
        if (!persist(false)) { m_needsRevokePersistence = true; return ReadError::PersistenceFailure; }
        m_needsRevokePersistence = false;
        return ReadError::None;
    }
    const ReadStatus read = m_controller.m_readFacade->getStatus();
    if (!read.accessEnabled) {
        const ReadError revoked = revoke();
        return revoked == ReadError::None ? ReadError::Disabled : revoked;
    }
    if (read.libraryId.isEmpty()) {
        const ReadError revoked = revoke();
        return revoked == ReadError::None ? ReadError::LibraryChanged : revoked;
    }
    if (m_enabled && m_libraryId != read.libraryId) revoke();
    m_enabled = true;
    m_libraryId = read.libraryId;
    if (!persist(true)) {
        m_enabled = false;
        m_needsRevokePersistence = true;
        retireRuntime();
        return ReadError::PersistenceFailure;
    }
    m_needsRevokePersistence = true;
    rotateRuntime();
    return m_permit ? ReadError::None : ReadError::Disabled;
}

std::shared_ptr<std::atomic_bool> WriteFacade::commitPermit() {
    return getStatus().accessEnabled ? m_permit : std::shared_ptr<std::atomic_bool>{};
}

qint64 WriteFacade::now() const { return m_clock ? m_clock() : m_receiptClock.elapsed(); }

void WriteFacade::setMonotonicClockForTesting(std::function<qint64()> clock) {
    if (!m_receipts.isEmpty() || m_outstanding != 0 || !clock) return;
    m_clock = std::move(clock);
    m_windowStarted = now();
}

void WriteFacade::retireReceiptWindow() {
    if (m_outstanding != 0) { m_rotationPending = true; return; }
    rotateRuntime();
    m_rotationPending = false;
    m_receipts.clear();
    m_receiptBytes = 0;
    m_windowStarted = now();
}

OperationResult WriteFacade::refuse(const QString &id, const QString &epoch, const QString &code,
                                    const QString &detail) const {
    return {id, epoch, OperationState::Refused, code, true, {}, bounded(detail), {}};
}

void WriteFacade::finish(const QString &id, const QString &epoch, OperationResult result) {
    const QString ticket = operationTicket(id, epoch);
    if (!m_activeOperations.remove(ticket)) return;
    if (auto connection = m_repositoryConnections.take(ticket); connection)
        QObject::disconnect(connection);
    --m_outstanding;
    const QString busyPath = m_activePaths.take(ticket);
    if (!busyPath.isEmpty()) m_busyPaths.remove(busyPath);
    if (epoch == m_epoch) {
        auto it = m_receipts.find(id);
        if (it != m_receipts.end()) it->result = std::move(result);
    }
    if (m_rotationPending && m_outstanding == 0) retireReceiptWindow();
}

void WriteFacade::trackRepositoryLifetime(const QString &id, const QString &epoch, const QString &path) {
    const QString ticket = operationTicket(id, epoch);
    QPointer<WriteFacade> self(this);
    auto connection = connect(&m_controller.repo(), &QObject::destroyed, this,
        [self, id, epoch, path] {
            if (!self) return;
            self->finish(id, epoch,
                {id, epoch, OperationState::Applied, QStringLiteral("repository_retired"), true, path,
                 QStringLiteral("The notes repository changed before the accepted write outcome was observed."),
                 QStringLiteral("superseded")});
        });
    m_repositoryConnections.insert(ticket, connection);
}

namespace {
void addRevisionField(QByteArray &material, const QByteArray &field) {
    material.append(QByteArray::number(field.size()));
    material.append(':');
    material.append(field);
}

bool secureEqual(const QByteArray &a, const QByteArray &b) {
    if (a.size() != b.size()) return false;
    unsigned char difference = 0;
    for (qsizetype i = 0; i < a.size(); ++i)
        difference |= static_cast<unsigned char>(a.at(i) ^ b.at(i));
    return difference == 0;
}

ReadSnapshot::SaveState sessionSaveState(NoteSession::State state) {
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

QByteArray revisionMac(const ValidatedWriteSnapshot &snapshot, const QByteArray &key) {
    QByteArray material;
    addRevisionField(material, QByteArrayLiteral("hyprnotes.write-revision.v1"));
    addRevisionField(material, snapshot.epoch.toUtf8());
    addRevisionField(material, snapshot.libraryId.toUtf8());
    addRevisionField(material, snapshot.relativePath.toUtf8());
    addRevisionField(material, snapshot.disk.fileId);
    addRevisionField(material, snapshot.disk.sha256);
    addRevisionField(material, QCryptographicHash::hash(snapshot.bytes, QCryptographicHash::Sha256));
    addRevisionField(material, snapshot.source == ReadSnapshot::Source::Disk ? QByteArrayLiteral("disk") : QByteArrayLiteral("open"));
    addRevisionField(material, QByteArray::number(snapshot.editorRevision));
    addRevisionField(material, snapshot.state == ReadSnapshot::SaveState::NotOpen ? QByteArrayLiteral("not_open")
                       : snapshot.state == ReadSnapshot::SaveState::Clean ? QByteArrayLiteral("clean")
                       : snapshot.state == ReadSnapshot::SaveState::Dirty ? QByteArrayLiteral("dirty")
                       : snapshot.state == ReadSnapshot::SaveState::Saving ? QByteArrayLiteral("saving")
                       : snapshot.state == ReadSnapshot::SaveState::Failed ? QByteArrayLiteral("failed")
                       : snapshot.state == ReadSnapshot::SaveState::Conflict ? QByteArrayLiteral("conflict")
                       : QByteArrayLiteral("removed"));
    return QMessageAuthenticationCode::hash(material, key, QCryptographicHash::Sha256).toHex();
}
}

QByteArray WriteFacade::captureWriteRevision(const QString &path, const ReadSnapshot &returned) {
    if (returned.relativePath != path) return {};
    const auto current = currentWriteSnapshot(path);
    if (!current || returned.source != current->source || returned.state != current->state
        || returned.bytes != current->bytes) return {};
    return revisionMac(*current, m_revisionKey);
}

std::optional<ValidatedWriteSnapshot> WriteFacade::validateWriteRevision(const QString &path,
                                                                           const QByteArray &revision,
                                                                           QString *error) {
    auto refuse = [error](const QString &message) -> std::optional<ValidatedWriteSnapshot> {
        if (error) *error = message;
        return std::nullopt;
    };
    if (revision.size() != 64) return refuse(QStringLiteral("invalid write revision"));
    for (const char c : revision)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return refuse(QStringLiteral("invalid write revision"));
    auto current = currentWriteSnapshot(path, error);
    if (!current) return std::nullopt;
    const QByteArray expected = revisionMac(*current, m_revisionKey);
    if (!secureEqual(revision, expected)) return refuse(QStringLiteral("write revision no longer matches current note state"));
    return current;
}

std::optional<ValidatedWriteSnapshot> WriteFacade::currentWriteSnapshot(const QString &path, QString *error) {
    auto refuse = [error](const QString &message) -> std::optional<ValidatedWriteSnapshot> {
        if (error) *error = message;
        return std::nullopt;
    };
    const WriteStatus status = getStatus();
    if (!status.accessEnabled) return refuse(QStringLiteral("editing access is disabled"));
    if (m_controller.m_readFacade->validateNotePath(path) != ReadError::None)
        return refuse(QStringLiteral("note path is unavailable"));
    ValidatedWriteSnapshot result;
    result.relativePath = path;
    result.epoch = status.epoch;
    result.libraryId = m_libraryId;
    NoteSession *session = m_controller.session(path);
    result.source = session ? ReadSnapshot::Source::OpenSession : ReadSnapshot::Source::Disk;
    result.state = session ? sessionSaveState(session->state()) : ReadSnapshot::SaveState::NotOpen;
    if (session) {
        result.bytes = session->editor()->toMarkdownBytes();
        result.editorRevision = session->editor()->revision();
        result.session = session;
    } else {
        result.editorRevision = -1;
    }
    QString diskError;
    if (!m_controller.repo().readConditionalSnapshot(path, &result.disk, &diskError))
        return refuse(QStringLiteral("disk note is unavailable"));
    if (!session) result.bytes = result.disk.bytes;
    hn::core::ConditionalSnapshot check;
    if (!m_controller.repo().readConditionalSnapshot(path, &check, &diskError)
        || check.fileId != result.disk.fileId || check.sha256 != result.disk.sha256 || check.bytes != result.disk.bytes)
        return refuse(QStringLiteral("disk note changed during validation"));
    if (session && (session != m_controller.session(path) || session->editor()->revision() != result.editorRevision
                    || session->editor()->toMarkdownBytes() != result.bytes))
        return refuse(QStringLiteral("open note changed during validation"));
    const WriteStatus after = getStatus();
    if (!after.accessEnabled || after.epoch != result.epoch || m_libraryId != result.libraryId)
        return refuse(QStringLiteral("write grant changed during validation"));
    return result;
}

OperationResult WriteFacade::createNote(const QString &title, const QString &folder, const QByteArray &content,
                                        const QString &operationId, const QString &writeEpoch) {
    return mutate(0, title, folder, content, {}, operationId, writeEpoch);
}

OperationResult WriteFacade::appendNote(const QString &path, const QByteArray &content, const QByteArray &writeRevision,
                                        const QString &operationId, const QString &writeEpoch) {
    return mutate(1, path, {}, content, writeRevision, operationId, writeEpoch);
}

OperationResult WriteFacade::updateNote(const QString &path, const QByteArray &content, const QByteArray &writeRevision,
                                        const QString &operationId, const QString &writeEpoch) {
    return mutate(2, path, {}, content, writeRevision, operationId, writeEpoch);
}

OperationResult WriteFacade::getOperationStatus(const QString &operationId, const QString &writeEpoch) {
    const WriteStatus status = getStatus();
    const QString id = normalizedUuid(operationId), epoch = normalizedUuid(writeEpoch);
    if (id.isEmpty() || epoch.isEmpty() || epoch != status.epoch)
        return {id, epoch, OperationState::EpochExpired, QStringLiteral("operation_epoch_expired"), true, {}, {}, {}};
    if (now() - m_windowStarted >= kReceiptWindowMs) {
        m_rotationPending = true;
        if (m_outstanding == 0) {
            retireReceiptWindow();
            return {id, epoch, OperationState::EpochExpired, QStringLiteral("operation_epoch_expired"), true, {}, {}, {}};
        }
    }
    const auto it = m_receipts.constFind(id);
    if (it == m_receipts.cend())
        return {id, epoch, OperationState::Refused, QStringLiteral("operation_not_found"), true, {}, {}, {}};
    return it->result;
}

OperationResult WriteFacade::mutate(int operation, const QString &pathOrTitle, const QString &folder,
                                    const QByteArray &content, const QByteArray &writeRevision,
                                    const QString &operationId, const QString &writeEpoch) {
    const WriteStatus status = getStatus();
    const QString id = normalizedUuid(operationId), epoch = normalizedUuid(writeEpoch);
    if (!status.accessEnabled) return refuse(id, epoch, QStringLiteral("editing_disabled"));
    if (id.isEmpty()) return refuse({}, epoch, QStringLiteral("invalid_operation_id"));
    if (epoch.isEmpty() || epoch != status.epoch)
        return {id, epoch, OperationState::EpochExpired, QStringLiteral("operation_epoch_expired"), true, {}, {}, {}};
    if (now() - m_windowStarted >= kReceiptWindowMs) {
        m_rotationPending = true;
        if (m_outstanding == 0) {
            retireReceiptWindow();
            return {id, epoch, OperationState::EpochExpired, QStringLiteral("operation_epoch_expired"), true, {}, {}, {}};
        }
    }
    if (pathOrTitle.size() > 4096 || folder.size() > 4096 || content.size() > kMaxRequestBytes)
        return refuse(id, epoch, QStringLiteral("request_too_large"));
    const QString opName = operation == 0 ? QStringLiteral("create") : operation == 1 ? QStringLiteral("append") : QStringLiteral("update");
    QString value = pathOrTitle;
    QString normalizedFolder = folder;
    if (operation == 0) {
        if (normalizedFolder != QStringLiteral(".") && !safeRelative(normalizedFolder)) return refuse(id, epoch, QStringLiteral("invalid_request"));
        if (normalizedFolder == QStringLiteral(".")) normalizedFolder.clear();
        normalizedFolder = QDir::cleanPath(normalizedFolder);
        if (normalizedFolder == QStringLiteral(".")) normalizedFolder.clear();
        value.replace(QRegularExpression(QStringLiteral("[/\\\\\\x00-\\x1f]")), QStringLiteral(" "));
        value = value.trimmed();
        while (value.startsWith('.')) value.remove(0, 1);
        value = value.trimmed();
        if (value.isEmpty()) value = QStringLiteral("Untitled");
        value = value.left(120);
    } else {
        if (!safeRelative(value) || !value.endsWith(QStringLiteral(".md"), Qt::CaseInsensitive))
            return refuse(id, epoch, QStringLiteral("invalid_request"));
        value = QDir::cleanPath(value);
    }
    const QByteArray titleBytes = value.toUtf8(), folderBytes = normalizedFolder.toUtf8();
    if (QString::fromUtf8(titleBytes) != value || QString::fromUtf8(folderBytes) != normalizedFolder
        || !validUtf8(content) || content.size() > kMaxContentBytes || titleBytes.size() > 4096
        || folderBytes.size() > 4096 || (operation != 0 && (writeRevision.size() != 64
            || std::any_of(writeRevision.cbegin(), writeRevision.cend(), [](char c) {
                return !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
            }))))
        return refuse(id, epoch, QStringLiteral("invalid_request"));

    QJsonObject payload{{QStringLiteral("op"), opName}, {QStringLiteral("value"), value},
                        {QStringLiteral("folder"), normalizedFolder},
                        {QStringLiteral("content"), QString::fromUtf8(content)},
                        {QStringLiteral("revision"), QString::fromLatin1(writeRevision)}};
    const QByteArray canonical = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    QJsonObject request = payload;
    request.insert(QStringLiteral("operationId"), id);
    request.insert(QStringLiteral("writeEpoch"), epoch);
    if (QJsonDocument(request).toJson(QJsonDocument::Compact).size() > kMaxRequestBytes)
        return refuse(id, epoch, QStringLiteral("request_too_large"));
    const QByteArray payloadHash = QCryptographicHash::hash(canonical, QCryptographicHash::Sha256);
    if (auto existing = m_receipts.constFind(id); existing != m_receipts.cend()) {
        if (secureEqual(existing->payloadHash, payloadHash)) return existing->result;
        return refuse(id, epoch, QStringLiteral("operation_id_reused"));
    }

    if (now() - m_windowStarted >= kReceiptWindowMs) m_rotationPending = true;
    // Reserve for the eventual receipt, not just its current Accepted form. The
    // fixed allowance covers bounded code/detail/persistence strings and the
    // largest generated create suffix; the variable allowance covers QString
    // storage and worst-case JSON escaping (a UTF-8 byte can expand to `\\u00XX`).
    const qsizetype variableUtf8 = id.toUtf8().size() + epoch.toUtf8().size()
        + titleBytes.size() + folderBytes.size();
    const qsizetype variableQString = (id.size() + epoch.size() + value.size() + normalizedFolder.size()) * qsizetype(2);
    const qsizetype reserved = 1024 + variableQString + variableUtf8 * qsizetype(6)
        + (operation == 0 ? qsizetype(32) : qsizetype(0));
    if (!m_rotationPending && (m_receipts.size() >= kMaxReceiptCount || m_receiptBytes + reserved > kMaxReceiptBytes))
        m_rotationPending = true;
    if (m_rotationPending) {
        if (m_outstanding == 0) retireReceiptWindow();
        return refuse(id, epoch, QStringLiteral("retry_window"), QStringLiteral("write receipt window is rotating"));
    }

    OperationResult accepted{id, epoch, OperationState::Accepted, QStringLiteral("accepted"), false, {}, {}, QStringLiteral("pending")};
    m_receipts.insert(id, Receipt{accepted, payloadHash, reserved});
    m_receiptBytes += reserved;
    auto terminalRefusal = [this, &id, &epoch](QString code, QString detail = {}) {
        OperationResult result = refuse(id, epoch, code, detail);
        m_receipts[id].result = result;
        return result;
    };
    if (m_outstanding >= kMaxActiveWrites)
        return terminalRefusal(QStringLiteral("busy"), QStringLiteral("too many assistant writes are active"));

    QString targetKey;
    QString path = value;
    if (operation == 0) {
        if (normalizedFolder.startsWith('/') || normalizedFolder.contains('\\')
            || normalizedFolder.split('/').contains(QStringLiteral("..")))
            return terminalRefusal(QStringLiteral("folder_unavailable"));
        const QString absoluteFolder = normalizedFolder.isEmpty() ? m_controller.repo().root() : m_controller.repo().absolutePath(normalizedFolder);
        const QFileInfo folderInfo(absoluteFolder);
        if (absoluteFolder.isEmpty() || !folderInfo.isDir() || folderInfo.isSymLink())
            return terminalRefusal(QStringLiteral("folder_unavailable"), QStringLiteral("folder must already exist inside the notes library"));
        targetKey = QStringLiteral("create:") + normalizedFolder + QLatin1Char('/') + path;
    } else {
        const ReadError pathResult = m_controller.m_readFacade->validateNotePath(path);
        if (pathResult != ReadError::None)
            return terminalRefusal(QStringLiteral("note_unavailable"), QStringLiteral("note path is unavailable"));
        targetKey = path;
    }
    if (targetKey.toUtf8().size() > 4096) return terminalRefusal(QStringLiteral("invalid_request"));
    if (m_busyPaths.contains(targetKey)) return terminalRefusal(QStringLiteral("busy"), QStringLiteral("another write is active for this note"));

    std::optional<ValidatedWriteSnapshot> snapshot;
    QByteArray nextBytes;
    if (operation != 0) {
        QString error;
        snapshot = validateWriteRevision(path, writeRevision, &error);
        if (!snapshot) return terminalRefusal(QStringLiteral("stale_revision"), error);
        if (snapshot->state == ReadSnapshot::SaveState::Saving || snapshot->state == ReadSnapshot::SaveState::Failed
            || snapshot->state == ReadSnapshot::SaveState::Conflict || snapshot->state == ReadSnapshot::SaveState::Removed)
            return terminalRefusal(QStringLiteral("note_busy"), QStringLiteral("note has unresolved save state"));
        if (operation == 1) {
            if (snapshot->bytes.size() + content.size() > kMaxContentBytes)
                return terminalRefusal(QStringLiteral("content_too_large"));
            nextBytes = snapshot->bytes + content;
        } else nextBytes = content;
        if (nextBytes == snapshot->bytes) {
            OperationResult result{id, epoch,
                snapshot->bytes == snapshot->disk.bytes ? OperationState::Saved : OperationState::Applied,
                QStringLiteral("no_change"), true, path, {},
                snapshot->bytes == snapshot->disk.bytes ? QStringLiteral("saved") : QStringLiteral("unchanged_draft")};
            m_receipts[id].result = result;
            return result;
        }
    }

    m_busyPaths.insert(targetKey);
    const QString ticket = operationTicket(id, epoch);
    m_activeOperations.insert(ticket);
    m_activePaths.insert(ticket, targetKey);
    ++m_outstanding;

    if (operation == 0) {
        const auto permit = commitPermit();
        if (!permit) {
            OperationResult result = refuse(id, epoch, QStringLiteral("editing_disabled"));
            finish(id, epoch, result);
            return result;
        }
        trackRepositoryLifetime(id, epoch, targetKey);
        QPointer<WriteFacade> self(this);
        m_controller.repo().createExclusive(normalizedFolder, path, content,
            [self, id, epoch](hn::core::ConditionalWriteResult writeResult) {
                if (!self) return;
                OperationResult result{id, epoch, OperationState::Failed, {}, true, writeResult.path, bounded(writeResult.detail), QStringLiteral("failed")};
                switch (writeResult.kind) {
                case hn::core::ConditionalWriteKind::Saved:
                    result.state = OperationState::Saved; result.code = QStringLiteral("saved"); result.persistence = QStringLiteral("saved");
                    self->m_controller.notifyClosedWrite(writeResult.path);
                    if (!self) return;
                    break;
                case hn::core::ConditionalWriteKind::Conflict:
                    result.state = OperationState::Conflict; result.code = QStringLiteral("conflict"); result.persistence = QStringLiteral("conflict"); break;
                case hn::core::ConditionalWriteKind::Refused:
                    result.state = OperationState::Refused; result.code = QStringLiteral("write_refused"); break;
                case hn::core::ConditionalWriteKind::Missing:
                    result.state = OperationState::Failed; result.code = QStringLiteral("missing"); break;
                case hn::core::ConditionalWriteKind::InvalidPath:
                    result.state = OperationState::Refused; result.code = QStringLiteral("invalid_path"); break;
                case hn::core::ConditionalWriteKind::UnsafePath:
                    result.state = OperationState::Refused; result.code = QStringLiteral("unsafe_path"); break;
                case hn::core::ConditionalWriteKind::IoError:
                    result.state = OperationState::Failed; result.code = QStringLiteral("io_error"); break;
                }
                self->finish(id, epoch, result);
            }, permit);
        m_receipts[id].result = accepted;
        return accepted;
    }

    if (!snapshot) {
        OperationResult result = refuse(id, epoch, QStringLiteral("invalid_request"));
        finish(id, epoch, result);
        return result;
    }
    if (snapshot->session) {
        NoteSession *session = snapshot->session.data();
        QString error;
        if (!session || !session->enableSecureSaves(snapshot->disk, &error)) {
            OperationResult result = terminalRefusal(QStringLiteral("note_busy"), error);
            finish(id, epoch, result);
            return result;
        }
        auto fresh = validateWriteRevision(path, writeRevision, &error);
        if (!fresh || fresh->session != session || fresh->editorRevision != snapshot->editorRevision) {
            OperationResult result = terminalRefusal(QStringLiteral("stale_revision"), error);
            finish(id, epoch, result);
            return result;
        }
        auto operationDetail = std::make_shared<QString>();
        OperationResult applied{id, epoch, OperationState::Applied, QStringLiteral("applied"), false, path, {}, QStringLiteral("pending")};
        m_receipts[id].result = applied;
        QPointer<WriteFacade> self(this);
        QPointer<NoteSession> sessionGuard(session);
        auto revision = std::make_shared<quint64>(0);
        auto hashes = std::make_shared<QPair<QByteArray, QByteArray>>();
        auto connections = std::make_shared<QList<QMetaObject::Connection>>();
        connections->append(connect(session, &NoteSession::saveFinished, this,
            [self, id, epoch, revision, hashes, operationDetail, connections, path](quint64 doneRevision, NoteSession::SaveOutcome outcome) {
                if (!self || doneRevision != *revision || *revision == 0) return;
                for (const auto &connection : *connections) QObject::disconnect(connection);
                OperationResult result{id, epoch, OperationState::Applied, QStringLiteral("applied"), true, path, *operationDetail, {}};
                switch (outcome) {
                case NoteSession::SaveOutcome::Saved:
                    result.persistence = hashes->first == hashes->second ? QStringLiteral("saved") : QStringLiteral("transformed");
                    result.state = hashes->first == hashes->second ? OperationState::Saved : OperationState::Applied;
                    result.code = hashes->first == hashes->second ? QStringLiteral("saved") : QStringLiteral("pre_save_transformed");
                    if (hashes->first != hashes->second)
                        result.detail = bounded(result.detail + (result.detail.isEmpty() ? QString() : QStringLiteral(" "))
                                                + QStringLiteral("A pre-save hook changed the submitted bytes."));
                    break;
                case NoteSession::SaveOutcome::Failed: result.state = OperationState::Failed; result.persistence = QStringLiteral("failed"); result.code = QStringLiteral("save_failed"); break;
                case NoteSession::SaveOutcome::Conflict: result.state = OperationState::Conflict; result.persistence = QStringLiteral("conflict"); result.code = QStringLiteral("save_conflict"); break;
                case NoteSession::SaveOutcome::Superseded: result.persistence = QStringLiteral("superseded"); result.code = QStringLiteral("save_superseded"); break;
                case NoteSession::SaveOutcome::Unknown: result.persistence = QStringLiteral("superseded"); result.code = QStringLiteral("save_unknown"); break;
                }
                self->finish(id, epoch, result);
            }));
        connections->append(connect(session, &QObject::destroyed, this, [self, id, epoch, path, operationDetail, connections] {
            if (!self) return;
            for (const auto &connection : *connections) QObject::disconnect(connection);
            self->finish(id, epoch, {id, epoch, OperationState::Applied, QStringLiteral("session_closed"), true, path,
                                     bounded(*operationDetail + (operationDetail->isEmpty() ? QString() : QStringLiteral(" "))
                                             + QStringLiteral("Open note closed before exact save completion.")), QStringLiteral("superseded")});
        }));
        QString replaceError;
        const auto modeBefore = session->editor()->mode();
        if (!session->editor()->replaceMarkdownBytesUndoably(nextBytes, &replaceError)) {
            for (const auto &connection : *connections) QObject::disconnect(connection);
            OperationResult result = terminalRefusal(QStringLiteral("editor_refused"), replaceError);
            finish(id, epoch, result);
            return result;
        }
        if (!sessionGuard) return m_receipts.value(id).result;
        if (modeBefore == hn::editor::Mode::Visual && session->editor()->mode() == hn::editor::Mode::Source)
            *operationDetail = bounded(session->editor()->modeReason());
        m_receipts[id].result.detail = *operationDetail;
        if (session->editor()->toMarkdownBytes() != nextBytes) {
            for (const auto &connection : *connections) QObject::disconnect(connection);
            OperationResult result{id, epoch, OperationState::Applied, QStringLiteral("applied"), true, path,
                                   bounded(*operationDetail + (operationDetail->isEmpty() ? QString() : QStringLiteral(" "))
                                           + QStringLiteral("Buffer changed during operation.")), QStringLiteral("superseded")};
            finish(id, epoch, result);
            return result;
        }
        const auto submitted = session->flushWithRevision([revision, hashes](const NoteSession::SaveSubmission &submission) {
            *revision = submission.repositoryRevision;
            hashes->first = submission.capturedSha256;
            hashes->second = submission.submittedSha256;
        });
        if (!sessionGuard || !submitted || session->editor()->revision() != submitted->editorRevision || *revision != submitted->repositoryRevision) {
            for (const auto &connection : *connections) QObject::disconnect(connection);
            OperationResult result{id, epoch, OperationState::Applied, QStringLiteral("applied"), true, path,
                                   QStringLiteral("operation save could not be tied to its exact editor revision"), QStringLiteral("superseded")};
            finish(id, epoch, result);
            return m_receipts.value(id).result;
        }
        if (submitted->capturedSha256 != QCryptographicHash::hash(nextBytes, QCryptographicHash::Sha256)) {
            for (const auto &connection : *connections) QObject::disconnect(connection);
            OperationResult result{id, epoch, OperationState::Applied, QStringLiteral("applied"), true, path,
                                   QStringLiteral("buffer changed before operation save"), QStringLiteral("superseded")};
            finish(id, epoch, result);
            return m_receipts.value(id).result;
        }
        return m_receipts.value(id).result;
    }

    // Revalidate immediately before handing the exact snapshot to the secure conditional writer.
    QString error;
    auto fresh = validateWriteRevision(path, writeRevision, &error);
    if (!fresh || fresh->session) {
        OperationResult result = terminalRefusal(QStringLiteral("stale_revision"), error);
        finish(id, epoch, result);
        return result;
    }
    const auto permit = commitPermit();
    if (!permit) {
        OperationResult result = terminalRefusal(QStringLiteral("editing_disabled"));
        finish(id, epoch, result);
        return result;
    }
    hn::core::ConditionalWrite write{path, fresh->disk.fileId, fresh->disk.sha256, nextBytes, permit};
    trackRepositoryLifetime(id, epoch, path);
    m_controller.repo().writeConditional(write, [self = QPointer<WriteFacade>(this), id, epoch](hn::core::ConditionalWriteResult writeResult) {
        if (!self) return;
        OperationResult result{id, epoch, OperationState::Failed, {}, true, writeResult.path, bounded(writeResult.detail), QStringLiteral("failed")};
        switch (writeResult.kind) {
        case hn::core::ConditionalWriteKind::Saved:
            result.state = OperationState::Saved; result.code = QStringLiteral("saved"); result.persistence = QStringLiteral("saved");
            self->m_controller.notifyClosedWrite(writeResult.path);
            if (!self) return;
            break;
        case hn::core::ConditionalWriteKind::Conflict:
            result.state = OperationState::Conflict; result.code = QStringLiteral("conflict"); result.persistence = QStringLiteral("conflict"); break;
        case hn::core::ConditionalWriteKind::Refused:
            result.state = OperationState::Refused; result.code = QStringLiteral("write_refused"); break;
        case hn::core::ConditionalWriteKind::Missing:
            result.state = OperationState::Conflict; result.code = QStringLiteral("missing"); result.persistence = QStringLiteral("conflict"); break;
        case hn::core::ConditionalWriteKind::InvalidPath:
            result.state = OperationState::Refused; result.code = QStringLiteral("invalid_path"); break;
        case hn::core::ConditionalWriteKind::UnsafePath:
            result.state = OperationState::Refused; result.code = QStringLiteral("unsafe_path"); break;
        case hn::core::ConditionalWriteKind::IoError:
            result.state = OperationState::Failed; result.code = QStringLiteral("io_error"); break;
        }
        self->finish(id, epoch, result);
    });
    accepted.path = path;
    m_receipts[id].result = accepted;
    return accepted;
}

} // namespace hn::app
