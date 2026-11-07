#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "hn/platform/read_service.h"

#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QLockFile>
#include <QPointer>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QSocketNotifier>
#include <QHash>
#include <cerrno>
#include <cstddef>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <algorithm>
#include <vector>
#include <poll.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace hn::platform {
namespace {

constexpr int ProtocolVersion = 1;
constexpr int EndpointProbeMs = 250;
constexpr int LockWaitMs = 1000;

struct RequestData {
  QJsonObject object;
  QString id;
  QString operation;
  QString capability;
  QString errorCode;
  QString errorMessage;
};

QByteArray encodeResponse(const QString &id, const QJsonObject &body, QString *errorCode) {
  QJsonObject wrapped{{QStringLiteral("version"), ProtocolVersion},
                      {QStringLiteral("id"), id},
                      {QStringLiteral("ok"), body.value(QStringLiteral("ok"))}};
  if (body.value(QStringLiteral("ok")).toBool())
    wrapped.insert(QStringLiteral("result"), body.value(QStringLiteral("result")));
  else
    wrapped.insert(QStringLiteral("error"), body.value(QStringLiteral("error")));

  QByteArray payload = QJsonDocument(wrapped).toJson(QJsonDocument::Compact);
  if (payload.size() <= ReadServiceLimits::MaxResponseBytes) {
    QByteArray framed(4, Qt::Uninitialized);
    const quint32 length = quint32(payload.size());
    framed[0] = char(length >> 24);
    framed[1] = char(length >> 16);
    framed[2] = char(length >> 8);
    framed[3] = char(length);
    return framed + payload;
  }

  if (errorCode) *errorCode = QStringLiteral("oversized_response");
  QJsonObject failure{{QStringLiteral("version"), ProtocolVersion},
                      {QStringLiteral("id"), id},
                      {QStringLiteral("ok"), false},
                      {QStringLiteral("error"), QJsonObject{
                          {QStringLiteral("code"), QStringLiteral("oversized_response")},
                          {QStringLiteral("message"), QStringLiteral("Response exceeds the configured limit.")}}}};
  payload = QJsonDocument(failure).toJson(QJsonDocument::Compact);
  QByteArray framed(4, Qt::Uninitialized);
  const quint32 length = quint32(payload.size());
  framed[0] = char(length >> 24);
  framed[1] = char(length >> 16);
  framed[2] = char(length >> 8);
  framed[3] = char(length);
  return framed + payload;
}

bool exactKeys(const QJsonObject &object, std::initializer_list<QString> keys) {
  if (object.size() != qsizetype(keys.size())) return false;
  for (const QString &key : keys)
    if (!object.contains(key)) return false;
  return true;
}

bool validUtf16(const QString &value) {
  return QString::fromUtf8(value.toUtf8()) == value;
}

RequestData decodeRequest(const QByteArray &payload) {
  RequestData result;
  QJsonParseError parseError{};
  const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
  if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
    result.errorCode = QStringLiteral("malformed_request");
    result.errorMessage = QStringLiteral("Request must be a JSON object.");
    return result;
  }
  result.object = document.object();
  const QJsonObject &request = result.object;
  const QJsonValue id = request.value(QStringLiteral("id"));
  if (!exactKeys(request, {QStringLiteral("version"), QStringLiteral("id"),
                           QStringLiteral("capability"), QStringLiteral("operation"),
                           QStringLiteral("arguments")}) || !id.isString()) {
    result.errorCode = QStringLiteral("malformed_request");
    result.errorMessage = QStringLiteral("Request fields are malformed.");
    return result;
  }
  result.id = id.toString();
  const QByteArray idBytes = result.id.toUtf8();
  if (idBytes.isEmpty() || idBytes.size() > 64 || idBytes.contains('\0')) {
    result.errorCode = QStringLiteral("malformed_request");
    result.errorMessage = QStringLiteral("Request ID must contain 1 to 64 UTF-8 bytes.");
    result.id.clear();
    return result;
  }

  const QJsonValue version = request.value(QStringLiteral("version"));
  if (!version.isDouble() || version.toDouble() != ProtocolVersion) {
    result.errorCode = QStringLiteral("incompatible_version");
    result.errorMessage = QStringLiteral("Protocol version is not supported.");
    return result;
  }
  const QJsonValue capability = request.value(QStringLiteral("capability"));
  const QJsonValue operation = request.value(QStringLiteral("operation"));
  const QJsonValue arguments = request.value(QStringLiteral("arguments"));
  if (!capability.isString() || !operation.isString() || !arguments.isObject()) {
    result.errorCode = QStringLiteral("malformed_request");
    result.errorMessage = QStringLiteral("Request fields are malformed.");
    return result;
  }
  result.capability = capability.toString();
  static const QRegularExpression capabilityPattern(QStringLiteral("^[0-9a-f]{64}$"));
  if (!capabilityPattern.match(result.capability).hasMatch()) {
    result.errorCode = QStringLiteral("malformed_request");
    result.errorMessage = QStringLiteral("Capability has an invalid format.");
    return result;
  }

  result.operation = operation.toString();
  const QJsonObject args = arguments.toObject();
  if (result.operation == QStringLiteral("get_status")) {
    if (!args.isEmpty()) {
      result.errorCode = QStringLiteral("malformed_request");
      result.errorMessage = QStringLiteral("get_status takes no arguments.");
    }
  } else if (result.operation == QStringLiteral("read_note")) {
    const QJsonValue path = args.value(QStringLiteral("path"));
    if (!exactKeys(args, {QStringLiteral("path")}) || !path.isString() || path.toString().isEmpty()) {
      result.errorCode = QStringLiteral("malformed_request");
      result.errorMessage = QStringLiteral("read_note requires one path argument.");
    }
  } else if (result.operation == QStringLiteral("search_notes")) {
    const QSet<QString> allowed{QStringLiteral("text"), QStringLiteral("limit"),
                                 QStringLiteral("cursor"), QStringLiteral("folder"),
                                 QStringLiteral("tag")};
    bool valid = args.contains(QStringLiteral("text")) && args.contains(QStringLiteral("limit"));
    for (auto it = args.constBegin(); it != args.constEnd(); ++it)
      if (!allowed.contains(it.key())) valid = false;
    const QJsonValue text = args.value(QStringLiteral("text"));
    const QJsonValue limit = args.value(QStringLiteral("limit"));
    valid = valid && text.isString() && text.toString().toUtf8().size() <= 4096 &&
            limit.isDouble() && limit.toDouble() >= 1 && limit.toDouble() <= 50 &&
            std::floor(limit.toDouble()) == limit.toDouble();
    for (const QString &key : {QStringLiteral("cursor"), QStringLiteral("folder"), QStringLiteral("tag")}) {
      if (!args.contains(key)) continue;
      const QJsonValue value = args.value(key);
      const qsizetype cap = key == QStringLiteral("tag") ? 256 : 4096;
      if (!value.isString() || value.toString().toUtf8().size() > cap) valid = false;
    }
    if (!valid) {
      result.errorCode = QStringLiteral("malformed_request");
      result.errorMessage = QStringLiteral("search_notes arguments are malformed.");
    }
  } else if (result.operation == QStringLiteral("create_note")) {
    const QSet<QString> allowed{QStringLiteral("title"), QStringLiteral("folder"),
                                QStringLiteral("content"), QStringLiteral("operationId"),
                                QStringLiteral("writeEpoch")};
    bool valid = args.contains(QStringLiteral("title")) && args.contains(QStringLiteral("content"))
        && args.contains(QStringLiteral("operationId")) && args.contains(QStringLiteral("writeEpoch"));
    for (auto it = args.constBegin(); it != args.constEnd(); ++it)
      if (!allowed.contains(it.key())) valid = false;
    const QJsonValue title = args.value(QStringLiteral("title"));
    const QJsonValue folder = args.value(QStringLiteral("folder"));
    const QJsonValue content = args.value(QStringLiteral("content"));
    const QJsonValue operationId = args.value(QStringLiteral("operationId"));
    const QJsonValue writeEpoch = args.value(QStringLiteral("writeEpoch"));
    if ((title.isString() && !validUtf16(title.toString()))
        || (folder.isString() && !validUtf16(folder.toString()))
        || (content.isString() && !validUtf16(content.toString()))) {
      result.errorCode = QStringLiteral("invalid_utf16");
      result.errorMessage = QStringLiteral("Write text contains an invalid UTF-16 surrogate sequence.");
      return result;
    }
    static const QRegularExpression uuid(QStringLiteral("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    valid = valid && title.isString() && title.toString().toUtf8().size() <= 4096
        && content.isString() && content.toString().toUtf8().size() <= ReadServiceLimits::MaxRequestBytes
        && operationId.isString() && uuid.match(operationId.toString()).hasMatch()
        && writeEpoch.isString() && uuid.match(writeEpoch.toString()).hasMatch();
    if (args.contains(QStringLiteral("folder")))
      valid = valid && folder.isString() && folder.toString().toUtf8().size() <= 4096;
    if (!valid) {
      result.errorCode = QStringLiteral("malformed_request");
      result.errorMessage = QStringLiteral("create_note arguments are malformed.");
    }
  } else if (result.operation == QStringLiteral("append_note") || result.operation == QStringLiteral("update_note")) {
    const QSet<QString> allowed{QStringLiteral("path"), QStringLiteral("content"),
                                QStringLiteral("writeRevision"), QStringLiteral("operationId"),
                                QStringLiteral("writeEpoch")};
    bool valid = args.size() == allowed.size();
    for (auto it = args.constBegin(); it != args.constEnd(); ++it)
      if (!allowed.contains(it.key())) valid = false;
    const QJsonValue path = args.value(QStringLiteral("path"));
    const QJsonValue content = args.value(QStringLiteral("content"));
    const QJsonValue revision = args.value(QStringLiteral("writeRevision"));
    const QJsonValue operationId = args.value(QStringLiteral("operationId"));
    const QJsonValue writeEpoch = args.value(QStringLiteral("writeEpoch"));
    if ((path.isString() && !validUtf16(path.toString()))
        || (content.isString() && !validUtf16(content.toString()))) {
      result.errorCode = QStringLiteral("invalid_utf16");
      result.errorMessage = QStringLiteral("Write text contains an invalid UTF-16 surrogate sequence.");
      return result;
    }
    static const QRegularExpression uuid(QStringLiteral("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    static const QRegularExpression hash(QStringLiteral("^[0-9a-f]{64}$"));
    valid = valid && path.isString() && !path.toString().isEmpty()
        && path.toString().toUtf8().size() <= 4096
        && content.isString() && content.toString().toUtf8().size() <= ReadServiceLimits::MaxRequestBytes
        && revision.isString() && hash.match(revision.toString()).hasMatch()
        && operationId.isString() && uuid.match(operationId.toString()).hasMatch()
        && writeEpoch.isString() && uuid.match(writeEpoch.toString()).hasMatch();
    if (!valid) {
      result.errorCode = QStringLiteral("malformed_request");
      result.errorMessage = result.operation + QStringLiteral(" arguments are malformed.");
    }
  } else if (result.operation == QStringLiteral("get_operation_status")) {
    const QSet<QString> allowed{QStringLiteral("operationId"), QStringLiteral("writeEpoch")};
    const QJsonValue operationId = args.value(QStringLiteral("operationId"));
    const QJsonValue writeEpoch = args.value(QStringLiteral("writeEpoch"));
    static const QRegularExpression uuid(QStringLiteral("^[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}$"));
    bool valid = args.size() == allowed.size();
    for (auto it = args.constBegin(); it != args.constEnd(); ++it)
      if (!allowed.contains(it.key())) valid = false;
    valid = valid && operationId.isString() && uuid.match(operationId.toString()).hasMatch()
        && writeEpoch.isString() && uuid.match(writeEpoch.toString()).hasMatch();
    if (!valid) {
      result.errorCode = QStringLiteral("malformed_request");
      result.errorMessage = QStringLiteral("get_operation_status arguments are malformed.");
    }
  } else {
    result.errorCode = QStringLiteral("unsupported_operation");
    result.errorMessage = QStringLiteral("Operation is not supported.");
  }
  return result;
}

bool sameUserPeer(QLocalSocket *socket) {
  const qintptr descriptor = socket->socketDescriptor();
  if (descriptor < 0) return false;
  struct ucred credentials{};
  socklen_t length = sizeof(credentials);
  return ::getsockopt(int(descriptor), SOL_SOCKET, SO_PEERCRED,
                      &credentials, &length) == 0 && credentials.uid == ::getuid();
}

bool ownerOnlyDirectory(const QString &path) {
  struct stat info{};
  const QByteArray encoded = QFile::encodeName(path);
  if (::lstat(encoded.constData(), &info) != 0 || !S_ISDIR(info.st_mode)) return false;
  return info.st_uid == ::getuid() && (info.st_mode & 0077) == 0;
}

bool endpointMetadata(const QByteArray &path, struct stat *info) {
  return ::lstat(path.constData(), info) == 0;
}

enum class ProbeResult { Refused, Connected, Uncertain };

ProbeResult probeEndpoint(const QByteArray &path) {
  const int descriptor = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (descriptor < 0) return ProbeResult::Uncertain;
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  std::memcpy(address.sun_path, path.constData(), size_t(path.size()));
  address.sun_path[path.size()] = '\0';
  const socklen_t length = socklen_t(offsetof(sockaddr_un, sun_path) + size_t(path.size()) + 1);
  const int result = ::connect(descriptor, reinterpret_cast<sockaddr *>(&address), length);
  const int connectError = errno;
  if (result == 0 || connectError == EISCONN) {
    ::close(descriptor);
    return ProbeResult::Connected;
  }
  if (connectError == EINPROGRESS || connectError == EAGAIN || connectError == EALREADY) {
    pollfd item{descriptor, POLLOUT, 0};
    const int ready = ::poll(&item, 1, EndpointProbeMs);
    if (ready > 0) {
      int socketError = 0;
      socklen_t errorLength = sizeof(socketError);
      if (::getsockopt(descriptor, SOL_SOCKET, SO_ERROR, &socketError, &errorLength) == 0) {
        ::close(descriptor);
        return socketError == ECONNREFUSED || socketError == ENOENT
            ? ProbeResult::Refused : (socketError == 0 ? ProbeResult::Connected : ProbeResult::Uncertain);
      }
    }
    ::close(descriptor);
    return ProbeResult::Uncertain;
  }
  ::close(descriptor);
  if (connectError == ECONNREFUSED || connectError == ENOENT) return ProbeResult::Refused;
  return ProbeResult::Uncertain;
}

QString randomCapability() {
  unsigned char bytes[32];
  size_t offset = 0;
  while (offset < sizeof(bytes)) {
    const ssize_t count = ::getrandom(bytes + offset, sizeof(bytes) - offset, 0);
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) return {};
    offset += size_t(count);
  }
  return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(bytes), sizeof(bytes)).toHex());
}

} // namespace

struct ReadService::State {
  explicit State(ReadService *owner) : q(owner) {}

  struct ReplyGate {
    QMutex mutex;
    ReadService *owner = nullptr;
    bool active = true;
    bool used = false;
  };

  struct Client {
    QByteArray input;
    QTimer *frameTimer = nullptr;
    QTimer *writeTimer = nullptr;
    QTimer *operationTimer = nullptr;
    bool handling = false;
    bool replying = false;
    quint64 generation = 0;
    quint64 epoch = 0;
    QString id;
    bool operationCompleted = false;
    std::shared_ptr<ReplyGate> replyGate;
  };

  ReadService *q;
  int listener = -1;
  QSocketNotifier *acceptNotifier = nullptr;
  QSet<QLocalSocket *> clients;
  QHash<QLocalSocket *, Client> clientState;
  QLockFile *lock = nullptr;
  AsyncHandler handler;
  AccessState accessState;
  QString path;
  QString token;
  QByteArray endpointBytes;
  dev_t endpointDevice = 0;
  ino_t endpointInode = 0;
  quint64 generation = 0;
  std::vector<std::weak_ptr<ReplyGate>> replyGates;

  static void deactivateGate(const std::shared_ptr<ReplyGate> &gate) {
    if (!gate) return;
    QMutexLocker locker(&gate->mutex);
    gate->active = false;
    gate->owner = nullptr;
  }

  void acceptPending() {
    while (listener >= 0) {
      const int accepted = ::accept4(listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
      if (accepted < 0) {
        if (errno == EINTR) continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK) q->stop();
        return;
      }
      auto *socket = new QLocalSocket(q);
      if (!socket->setSocketDescriptor(accepted, QLocalSocket::ConnectedState)) {
        ::close(accepted);
        socket->deleteLater();
        continue;
      }
      socket->setReadBufferSize(ReadServiceLimits::MaxRequestBytes + 4);
      if (clients.size() >= ReadServiceLimits::MaxConnections || !sameUserPeer(socket)) {
        socket->disconnectFromServer();
        socket->deleteLater();
        continue;
      }
      clients.insert(socket);
      Client state;
      state.generation = generation;
      state.frameTimer = new QTimer(socket);
      state.frameTimer->setSingleShot(true);
      state.writeTimer = new QTimer(socket);
      state.writeTimer->setSingleShot(true);
      state.operationTimer = new QTimer(socket);
      state.operationTimer->setSingleShot(true);
      clientState.insert(socket, state);

      QObject::connect(state.frameTimer, &QTimer::timeout, q, [this, socket] {
        if (!clientState.contains(socket) || clientState[socket].handling) return;
        sendError(socket, QStringLiteral("timeout"), QStringLiteral("Request frame deadline expired."), {});
      });
      QObject::connect(state.writeTimer, &QTimer::timeout, q, [socket] {
        socket->abort();
      });
      QObject::connect(state.operationTimer, &QTimer::timeout, q, [this, socket] {
        auto client = clientState.find(socket);
        if (client == clientState.end() || client->operationCompleted) return;
        client->operationCompleted = true;
        deactivateGate(client->replyGate);
        sendError(socket, QStringLiteral("timeout"), QStringLiteral("Operation deadline expired."), client->id);
      });
      QObject::connect(socket, &QLocalSocket::readyRead, q, [this, socket] { receive(socket); });
      QObject::connect(socket, &QLocalSocket::bytesWritten, q, [this, socket](qint64) { finishWriteIfDrained(socket); });
      QObject::connect(socket, &QLocalSocket::disconnected, q, [this, socket] {
        const auto client = clientState.find(socket);
        if (client != clientState.end()) deactivateGate(client->replyGate);
        clients.remove(socket);
        clientState.remove(socket);
        socket->deleteLater();
      });
      state.frameTimer->start(ReadServiceLimits::FrameDeadlineMs);
      if (socket->bytesAvailable() > 0) receive(socket);
    }
  }

  void receive(QLocalSocket *socket) {
    auto it = clientState.find(socket);
    if (it == clientState.end() || it->handling || it->replying) return;
    const QByteArray chunk = socket->readAll();
    if (chunk.isEmpty()) return;
    if (it->input.size() > ReadServiceLimits::MaxRequestBytes + 4 - chunk.size()) {
      sendError(socket, QStringLiteral("oversized_request"), QStringLiteral("Request exceeds the configured limit."), {});
      return;
    }
    it->input += chunk;
    if (it->input.size() < 4) return;
    const auto *bytes = reinterpret_cast<const uchar *>(it->input.constData());
    const quint32 frameSize = (quint32(bytes[0]) << 24) | (quint32(bytes[1]) << 16) |
                              (quint32(bytes[2]) << 8) | quint32(bytes[3]);
    if (frameSize == 0) {
      sendError(socket, QStringLiteral("malformed_request"), QStringLiteral("Request frame is empty."), {});
      return;
    }
    if (frameSize > quint32(ReadServiceLimits::MaxRequestBytes)) {
      sendError(socket, QStringLiteral("oversized_request"), QStringLiteral("Request exceeds the configured limit."), {});
      return;
    }
    if (it->input.size() > 4 + qsizetype(frameSize)) {
      sendError(socket, QStringLiteral("malformed_request"), QStringLiteral("Only one request is allowed per connection."), {});
      return;
    }
    if (it->input.size() < 4 + qsizetype(frameSize)) return;

    it->handling = true;
    it->frameTimer->stop();
    const QByteArray payload = it->input.mid(4, qsizetype(frameSize));
    const RequestData request = decodeRequest(payload);
    if (!request.errorCode.isEmpty()) {
      sendError(socket, request.errorCode, request.errorMessage, request.id);
      return;
    }
    if (request.capability != token) {
      sendError(socket, QStringLiteral("unauthorized"), QStringLiteral("Capability is not valid for this endpoint."), request.id);
      return;
    }
    if (!accessState) {
      sendError(socket, QStringLiteral("access_disabled"), QStringLiteral("Read access is unavailable."), request.id);
      return;
    }
    QPointer<ReadService> ownerGuard(q);
    const auto access = accessState;
    const std::optional<quint64> epoch = access();
    if (!ownerGuard) return;
    it = clientState.find(socket);
    if (it == clientState.end()) return;
    if (!epoch) {
      sendError(socket, QStringLiteral("access_disabled"), QStringLiteral("Read access is unavailable."), request.id);
      return;
    }
    it->epoch = *epoch;
    it->id = request.id;
    it = clientState.find(socket);
    if (it == clientState.end()) return;
    const quint64 requestGeneration = it->generation;
    const quint64 requestEpoch = it->epoch;
    const QString requestId = it->id;
    const QString requestToken = token;
    auto replyGate = std::make_shared<ReplyGate>();
    replyGate->owner = q;
    it->replyGate = replyGate;
    replyGates.erase(std::remove_if(replyGates.begin(), replyGates.end(),
                                    [](const auto &weak) { return weak.expired(); }), replyGates.end());
    replyGates.emplace_back(replyGate);
    it->operationTimer->start(ReadServiceLimits::OperationDeadlineMs);
    QPointer<QLocalSocket> socketGuard(socket);
    Reply reply = [replyGate, socketGuard, requestGeneration, requestEpoch, requestId, requestToken](QJsonObject body) mutable {
      if (!State::validHandlerBody(body)) {
        body = {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), QStringLiteral("internal_error")},
                                                      {QStringLiteral("message"), QStringLiteral("Request could not be completed.")}}}};
      } else if (!body.value(QStringLiteral("ok")).toBool()) {
        const QString code = body.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString();
        body = {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), code},
                                                      {QStringLiteral("message"), QStringLiteral("Request could not be completed.")}}}};
      }
      QMutexLocker locker(&replyGate->mutex);
      if (!replyGate->active || replyGate->used || !replyGate->owner) return;
      replyGate->used = true;
      ReadService *owner = replyGate->owner;
      QMetaObject::invokeMethod(owner, [owner, replyGate, socketGuard, body = std::move(body), requestGeneration,
                                       requestEpoch, requestId, requestToken] {
      if (!owner->m_state) return;
      QLocalSocket *socket = socketGuard.data();
      if (!socket) return;
      State *state = owner->m_state.get();
      auto client = state->clientState.find(socket);
      if (client == state->clientState.end() || client->operationCompleted || socket->state() == QLocalSocket::UnconnectedState) return;
      client->operationCompleted = true;
      client->operationTimer->stop();
      State::deactivateGate(replyGate);
      if (state->generation != requestGeneration || state->token != requestToken) {
        state->sendError(socket, QStringLiteral("grant_changed"), QStringLiteral("Read access changed before delivery."), requestId);
        return;
      }
      const auto access = state->accessState;
      const std::optional<quint64> current = access ? access() : std::nullopt;
      if (!owner->m_state || !state->clientState.contains(socket)) return;
      if (!current) {
        state->sendError(socket, QStringLiteral("access_disabled"), QStringLiteral("Read access is unavailable."), requestId);
        return;
      }
      if (*current != requestEpoch) {
        state->sendError(socket, QStringLiteral("grant_changed"), QStringLiteral("Read access changed before delivery."), requestId);
        return;
      }
      state->sendBody(socket, requestId, body);
      }, Qt::QueuedConnection);
    };
    const auto dispatch = handler;
    try {
      dispatch(request.object, reply);
    } catch (...) {
      reply({{QStringLiteral("ok"), false},
             {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), QStringLiteral("internal_error")},
                                                   {QStringLiteral("message"), QStringLiteral("Request could not be completed.")}}}});
    }
  }

  static bool validHandlerBody(const QJsonObject &body) {
    const QJsonValue ok = body.value(QStringLiteral("ok"));
    if (!ok.isBool()) return false;
    if (ok.toBool())
      return body.value(QStringLiteral("result")).isObject();
    if (!body.value(QStringLiteral("error")).isObject()) return false;
    const QJsonObject error = body.value(QStringLiteral("error")).toObject();
    if (!error.value(QStringLiteral("code")).isString() || !error.value(QStringLiteral("message")).isString())
      return false;
    static const QRegularExpression stableCode(QStringLiteral("^[a-z][a-z0-9_]{0,63}$"));
    return stableCode.match(error.value(QStringLiteral("code")).toString()).hasMatch();
  }

  void sendError(QLocalSocket *socket, const QString &code, const QString &message, const QString &id) {
    if (!clientState.contains(socket) || clientState[socket].replying) return;
    QJsonObject body{{QStringLiteral("ok"), false},
                     {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), code},
                                                           {QStringLiteral("message"), message}}}};
    sendBody(socket, id, body);
  }

  void sendBody(QLocalSocket *socket, const QString &id, const QJsonObject &body) {
    auto it = clientState.find(socket);
    if (it == clientState.end() || it->replying || socket->state() == QLocalSocket::UnconnectedState) return;
    if (socket->bytesAvailable() > 0 || (!it->input.isEmpty() && it->input.size() >= 4 &&
        it->input.size() > 4 + qsizetype((quint32(quint8(it->input[0])) << 24) |
                                          (quint32(quint8(it->input[1])) << 16) |
                                          (quint32(quint8(it->input[2])) << 8) |
                                          quint32(quint8(it->input[3]))))) {
      socket->abort();
      return;
    }
    QString errorCode;
    const QByteArray frame = encodeResponse(id, body, &errorCode);
    if (frame.size() > ReadServiceLimits::MaxResponseBytes + 4 || frame.size() < 4) {
      socket->abort();
      return;
    }
    it->replying = true;
    it->writeTimer->start(ReadServiceLimits::ClientDeadlineMs);
    const qint64 queued = socket->write(frame);
    if (queued != frame.size()) {
      socket->abort();
      return;
    }
    socket->flush();
    finishWriteIfDrained(socket);
  }

  void finishWriteIfDrained(QLocalSocket *socket) {
    auto it = clientState.find(socket);
    if (it == clientState.end() || !it->replying || socket->bytesToWrite() != 0) return;
    it->writeTimer->stop();
    socket->disconnectFromServer();
  }

  void closeClients() {
    const auto openClients = clients.values();
    for (QLocalSocket *client : openClients) {
      if (!client) continue;
      auto it = clientState.find(client);
      if (it != clientState.end()) {
        if (it->frameTimer) it->frameTimer->stop();
        if (it->writeTimer) it->writeTimer->stop();
      }
      client->abort();
    }
    clients.clear();
    clientState.clear();
  }

  void closeListener() {
    if (acceptNotifier) {
      acceptNotifier->setEnabled(false);
      acceptNotifier->deleteLater();
      acceptNotifier = nullptr;
    }
    if (listener >= 0) {
      ::close(listener);
      listener = -1;
    }
  }

  void cleanupOwnedEndpoint() {
    if (endpointBytes.isEmpty() || endpointInode == 0) return;
    struct stat current{};
    if (endpointMetadata(endpointBytes, &current) && S_ISSOCK(current.st_mode) &&
        current.st_uid == ::getuid() && current.st_dev == endpointDevice && current.st_ino == endpointInode)
      ::unlink(endpointBytes.constData());
    endpointBytes.clear();
    endpointDevice = 0;
    endpointInode = 0;
  }
};

ReadService::ReadService(QObject *parent) : QObject(parent), m_state(std::make_unique<State>(this)) {}

ReadService::~ReadService() { stop(); }

bool ReadService::listen(const QString &endpointPath, Handler handler,
                         AccessState accessState, QString *error) {
  if (!handler) {
    stop();
    if (error) *error = QStringLiteral("Read service callbacks are unavailable.");
    return false;
  }
  return listenAsync(endpointPath, [handler = std::move(handler)](const QJsonObject &request, Reply reply) {
    reply(handler(request));
  }, std::move(accessState), error);
}

bool ReadService::listenAsync(const QString &endpointPath, AsyncHandler handler,
                              AccessState accessState, QString *error) {
  auto fail = [&](const QString &message) {
    if (error) *error = message;
    stop();
    return false;
  };
  stop();
  if (error) error->clear();
  if (!handler || !accessState)
    return fail(QStringLiteral("Read service callbacks are unavailable."));
  if (!endpointPath.startsWith(QLatin1Char('/')) || endpointPath.contains(QChar::Null))
    return fail(QStringLiteral("Endpoint path must be absolute."));
  const QFileInfo endpointInfo(endpointPath);
  const QString parentPath = endpointInfo.absolutePath();
  if (!ownerOnlyDirectory(parentPath))
    return fail(QStringLiteral("Endpoint parent must be an existing owner-only directory."));
  const QString canonicalParent = QFileInfo(parentPath).canonicalFilePath();
  const QString canonicalEndpoint = QDir::cleanPath(canonicalParent + QLatin1Char('/') + endpointInfo.fileName());
  if (canonicalParent.isEmpty() || QDir::cleanPath(endpointPath) != canonicalEndpoint)
    return fail(QStringLiteral("Endpoint path must not traverse a symlinked directory."));
  const QByteArray encodedPath = QFile::encodeName(canonicalEndpoint);
  if (encodedPath.isEmpty() || size_t(encodedPath.size()) + 1 >= sizeof(sockaddr_un{}.sun_path))
    return fail(QStringLiteral("Endpoint path is too long for a local socket."));

  auto *lock = new QLockFile(canonicalEndpoint + QStringLiteral(".lock"));
  if (!lock->tryLock(LockWaitMs)) {
    delete lock;
    return fail(QStringLiteral("Endpoint is locked by another service."));
  }

  struct stat before{};
  if (endpointMetadata(encodedPath, &before)) {
    if (!S_ISSOCK(before.st_mode) || before.st_uid != ::getuid() || (before.st_mode & 0077) != 0) {
      lock->unlock();
      delete lock;
      return fail(QStringLiteral("Existing endpoint is not an owned private socket."));
    }
    const ProbeResult probe = probeEndpoint(encodedPath);
    if (probe != ProbeResult::Refused) {
      lock->unlock();
      delete lock;
      return fail(QStringLiteral("Existing endpoint may still be active."));
    }
    struct stat afterProbe{};
    if (!endpointMetadata(encodedPath, &afterProbe) || !S_ISSOCK(afterProbe.st_mode) ||
        afterProbe.st_uid != ::getuid() || afterProbe.st_dev != before.st_dev || afterProbe.st_ino != before.st_ino) {
      lock->unlock();
      delete lock;
      return fail(QStringLiteral("Endpoint changed during stale-socket check."));
    }
    if (::unlink(encodedPath.constData()) != 0) {
      lock->unlock();
      delete lock;
      return fail(QStringLiteral("Stale endpoint could not be removed."));
    }
  } else if (errno != ENOENT) {
    lock->unlock();
    delete lock;
    return fail(QStringLiteral("Endpoint could not be inspected."));
  }

  // Own the listener descriptor and unlink ourselves. QLocalServer::close() unlinks
  // its stored pathname before an application can check whether that inode changed.
  const int listener = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (listener < 0) {
    lock->unlock();
    delete lock;
    return fail(QStringLiteral("Local read endpoint could not be started."));
  }
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  std::memcpy(address.sun_path, encodedPath.constData(), size_t(encodedPath.size()));
  const socklen_t addressLength = socklen_t(offsetof(sockaddr_un, sun_path) + size_t(encodedPath.size()) + 1);
  if (::bind(listener, reinterpret_cast<sockaddr *>(&address), addressLength) != 0) {
    ::close(listener);
    lock->unlock();
    delete lock;
    return fail(QStringLiteral("Local read endpoint could not be bound."));
  }
  m_state->listener = listener;
  struct stat created{};
  const bool hasCreatedMetadata = endpointMetadata(encodedPath, &created) &&
                                  S_ISSOCK(created.st_mode) && created.st_uid == ::getuid();
  if (hasCreatedMetadata) {
    m_state->endpointBytes = encodedPath;
    m_state->endpointDevice = created.st_dev;
    m_state->endpointInode = created.st_ino;
  }
  if (!hasCreatedMetadata || ::chmod(encodedPath.constData(), 0600) != 0 ||
      !endpointMetadata(encodedPath, &created) || !S_ISSOCK(created.st_mode) ||
      created.st_uid != ::getuid() || created.st_dev != m_state->endpointDevice ||
      created.st_ino != m_state->endpointInode || (created.st_mode & 0777) != 0600 ||
      ::listen(listener, ReadServiceLimits::MaxConnections) != 0) {
    m_state->closeListener();
    m_state->cleanupOwnedEndpoint();
    lock->unlock();
    delete lock;
    return fail(QStringLiteral("Local endpoint permissions could not be verified."));
  }
  const QString capability = randomCapability();
  if (capability.size() != 64) {
    m_state->closeListener();
    m_state->cleanupOwnedEndpoint();
    lock->unlock();
    delete lock;
    return fail(QStringLiteral("Secure endpoint capability could not be generated."));
  }

  m_state->path = canonicalEndpoint;
  m_state->endpointDevice = created.st_dev;
  m_state->endpointInode = created.st_ino;
  m_state->token = capability;
  m_state->handler = std::move(handler);
  m_state->accessState = std::move(accessState);
  m_state->lock = lock;
  ++m_state->generation;
  const quint64 listenGeneration = m_state->generation;
  m_state->acceptNotifier = new QSocketNotifier(listener, QSocketNotifier::Read, this);
  connect(m_state->acceptNotifier, &QSocketNotifier::activated, this, [this, listenGeneration] {
    if (m_state->generation == listenGeneration) m_state->acceptPending();
  });
  if (error) error->clear();
  return true;
}

void ReadService::stop() {
  if (!m_state) return;
  ++m_state->generation;
  for (const auto &weakGate : m_state->replyGates)
    if (const auto gate = weakGate.lock()) State::deactivateGate(gate);
  m_state->replyGates.clear();
  m_state->token.clear();
  m_state->handler = {};
  m_state->accessState = {};
  m_state->closeListener();
  m_state->closeClients();
  m_state->path.clear();
  m_state->cleanupOwnedEndpoint();
  if (m_state->lock) {
    m_state->lock->unlock();
    delete m_state->lock;
    m_state->lock = nullptr;
  }
}

bool ReadService::isListening() const { return m_state && m_state->listener >= 0 && !m_state->token.isEmpty(); }
QString ReadService::endpointPath() const { return m_state ? m_state->path : QString{}; }
QString ReadService::capability() const { return m_state ? m_state->token : QString{}; }

} // namespace hn::platform
