#include "hn/platform/read_service.h"

#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QPointer>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <cstring>
#include <cstddef>
#include <unistd.h>
#include <climits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>
#include <atomic>
#include <thread>

using hn::platform::ReadService;
using hn::platform::ReadServiceLimits;

namespace {
QByteArray frame(const QJsonObject &object) {
  const QByteArray payload = QJsonDocument(object).toJson(QJsonDocument::Compact);
  const quint32 size = quint32(payload.size());
  QByteArray result(4, Qt::Uninitialized);
  result[0] = char(size >> 24);
  result[1] = char(size >> 16);
  result[2] = char(size >> 8);
  result[3] = char(size);
  return result + payload;
}

QJsonObject request(const QString &operation = QStringLiteral("get_status"),
                    const QString &capability = QStringLiteral("@valid"),
                    const QString &id = QStringLiteral("test-1"),
                    QJsonObject arguments = {}) {
  return {{QStringLiteral("version"), 1},
          {QStringLiteral("id"), id},
          {QStringLiteral("capability"), capability},
          {QStringLiteral("operation"), operation},
          {QStringLiteral("arguments"), arguments}};
}

struct ReceivedFrame {
  bool hasHeader = false;
  bool complete = false;
  quint32 advertisedLength = 0;
  QByteArray payload;
};

ReceivedFrame exchangeRaw(const QString &path, const QByteArray &bytes,
                          int timeoutMs = ReadServiceLimits::ClientDeadlineMs) {
  ReceivedFrame received;
  QLocalSocket socket;
  socket.connectToServer(path);
  if (!socket.waitForConnected(timeoutMs)) return received;
  if (socket.write(bytes) != bytes.size()) return received;
  socket.flush();
  QElapsedTimer timer;
  timer.start();
  QByteArray incoming;
  while (timer.elapsed() < timeoutMs) {
    QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
    incoming += socket.readAll();
    if (incoming.size() >= 4) {
      const auto *b = reinterpret_cast<const uchar *>(incoming.constData());
      const quint32 length = (quint32(b[0]) << 24) | (quint32(b[1]) << 16) |
                             (quint32(b[2]) << 8) | quint32(b[3]);
      received.hasHeader = true;
      received.advertisedLength = length;
      if (length > quint32(ReadServiceLimits::MaxResponseBytes)) return received;
      if (length > quint32(INT_MAX)) return received;
      if (incoming.size() >= 4 + qsizetype(length)) {
        received.complete = true;
        received.payload = incoming.mid(4, qsizetype(length));
        return received;
      }
    }
    if (socket.state() == QLocalSocket::UnconnectedState && socket.bytesAvailable() == 0) return received;
    QTest::qWait(1);
  }
  return received;
}

QJsonObject exchange(const QString &path, const QByteArray &bytes,
                     int timeoutMs = ReadServiceLimits::ClientDeadlineMs) {
  const ReceivedFrame received = exchangeRaw(path, bytes, timeoutMs);
  if (!received.complete) return {};
  return QJsonDocument::fromJson(received.payload).object();
}

std::optional<quint64> enabledEpoch() { return quint64(7); }
}

class ReadServiceTest final : public QObject {
  Q_OBJECT
  QTemporaryDir m_dir;
  QString endpoint(const QString &name = QStringLiteral("read.sock")) const {
    return m_dir.filePath(name);
  }
  bool listen(ReadService &service, const QString &name = QStringLiteral("read.sock"),
              ReadService::Handler handler = [](const QJsonObject &) {
                return QJsonObject{{QStringLiteral("ok"), true},
                                   {QStringLiteral("result"), QJsonObject{{QStringLiteral("answer"), 42}}}};
              },
              ReadService::AccessState access = enabledEpoch) {
    return service.listen(endpoint(name), std::move(handler), std::move(access));
  }

private slots:
  void limitsMatchTheFrozenProtocolCaps() {
    QCOMPARE(ReadServiceLimits::MaxRequestBytes, qsizetype(65536));
    QCOMPARE(ReadServiceLimits::MaxResponseBytes, qsizetype(8388608));
    QCOMPARE(ReadServiceLimits::MaxNoteBytes, qsizetype(1048576));
    QCOMPARE(ReadServiceLimits::MaxConnections, 4);
    QCOMPARE(ReadServiceLimits::FrameDeadlineMs, 2000);
    QCOMPARE(ReadServiceLimits::ClientDeadlineMs, 5000);
    QCOMPARE(ReadServiceLimits::OperationDeadlineMs, 5000);
  }

  void listensWithPrivateEndpointAndFreshCapability() {
    ReadService service;
    QVERIFY(listen(service));
    QVERIFY(service.isListening());
    QCOMPARE(service.endpointPath(), endpoint());
    QVERIFY(QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(service.capability()).hasMatch());
    struct stat info{};
    QCOMPARE(::lstat(qPrintable(endpoint()), &info), 0);
    QVERIFY(S_ISSOCK(info.st_mode));
    QCOMPARE(info.st_uid, ::getuid());
    QCOMPARE(info.st_mode & 0777, mode_t(0600));
    service.stop();
    QVERIFY(!service.isListening());
    QVERIFY(service.capability().isEmpty());
    QVERIFY(!QFile::exists(endpoint()));
  }

  void framedStatusRequestRoundTripsAndWrapsOnlyHandlerBody() {
    ReadService service;
    int calls = 0;
    bool sawExpectedOperation = false;
    QVERIFY(listen(service, QStringLiteral("roundtrip.sock"), [&](const QJsonObject &got) {
      ++calls;
      sawExpectedOperation = got.value(QStringLiteral("operation")).toString() == QStringLiteral("get_status");
      return QJsonObject{{QStringLiteral("ok"), true},
                         {QStringLiteral("result"), QJsonObject{{QStringLiteral("state"), QStringLiteral("ready")}}},
                         {QStringLiteral("id"), QStringLiteral("handler-must-not-override")},
                         {QStringLiteral("extra"), true}};
    }));
    const auto reply = exchange(service.endpointPath(), frame(request(QStringLiteral("get_status"), service.capability())));
    QCOMPARE(calls, 1);
    QVERIFY(sawExpectedOperation);
    QCOMPARE(reply.value(QStringLiteral("version")).toInt(), 1);
    QCOMPARE(reply.value(QStringLiteral("id")).toString(), QStringLiteral("test-1"));
    QVERIFY(reply.value(QStringLiteral("ok")).toBool());
    QCOMPARE(reply.value(QStringLiteral("result")).toObject().value(QStringLiteral("state")).toString(), QStringLiteral("ready"));
    QVERIFY(!reply.contains(QStringLiteral("extra")));
  }

  void readNotePassesExactArgumentsToHandler() {
    ReadService service;
    const QJsonObject args{{QStringLiteral("path"), QStringLiteral("folder/note.md")}};
    bool sawExpectedArguments = false;
    QVERIFY(listen(service, QStringLiteral("read.sock"), [&](const QJsonObject &got) {
      sawExpectedArguments = got.value(QStringLiteral("arguments")).toObject() == args;
      return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{}}};
    }));
    const auto reply = exchange(service.endpointPath(), frame(request(QStringLiteral("read_note"), service.capability(), QStringLiteral("r1"), args)));
    QVERIFY(reply.value(QStringLiteral("ok")).toBool());
    QVERIFY(sawExpectedArguments);
    QCOMPARE(reply.value(QStringLiteral("id")).toString(), QStringLiteral("r1"));
  }

  void searchNotesValidatesExactArgumentShapeAndDispatches() {
    ReadService service;
    const QJsonObject args{{QStringLiteral("text"), QStringLiteral("alpha")},
                           {QStringLiteral("limit"), 10},
                           {QStringLiteral("cursor"), QStringLiteral("opaque")},
                           {QStringLiteral("folder"), QStringLiteral("Work")},
                           {QStringLiteral("tag"), QStringLiteral("todo")}};
    bool dispatched = false;
    QVERIFY(listen(service, QStringLiteral("search.sock"), [&](const QJsonObject &got) {
      dispatched = got.value(QStringLiteral("arguments")).toObject() == args;
      return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{}}};
    }));
    const auto reply = exchange(service.endpointPath(), frame(request(QStringLiteral("search_notes"), service.capability(), QStringLiteral("s1"), args)));
    QVERIFY(reply.value(QStringLiteral("ok")).toBool());
    QVERIFY(dispatched);
  }

  void asyncReplyCanCompleteLaterAndDuplicateIsIgnored() {
    ReadService service;
    ReadService::Reply delayed;
    QVERIFY(service.listenAsync(endpoint(QStringLiteral("async.sock")), [&](const QJsonObject &, ReadService::Reply reply) {
      delayed = std::move(reply);
    }, enabledEpoch));
    QLocalSocket client;
    client.connectToServer(service.endpointPath());
    QVERIFY(client.waitForConnected(500));
    const QByteArray wire = frame(request(QStringLiteral("get_status"), service.capability()));
    QCOMPARE(client.write(wire), qint64(wire.size()));
    client.flush();
    QTRY_VERIFY_WITH_TIMEOUT(bool(delayed), 500);
    delayed({{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{{QStringLiteral("done"), true}}}});
    delayed({{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{{QStringLiteral("stale"), true}}}});
    QTRY_VERIFY_WITH_TIMEOUT(client.bytesAvailable() >= 4, 1000);
    const QByteArray header = client.read(4);
    const auto *b = reinterpret_cast<const uchar *>(header.constData());
    const quint32 length = (quint32(b[0]) << 24) | (quint32(b[1]) << 16) |
                           (quint32(b[2]) << 8) | quint32(b[3]);
    QTRY_VERIFY_WITH_TIMEOUT(client.bytesAvailable() >= qint64(length), 1000);
    const QJsonObject response = QJsonDocument::fromJson(client.read(qint64(length))).object();
    QCOMPARE(response.value(QStringLiteral("id")).toString(), QStringLiteral("test-1"));
    QVERIFY(response.value(QStringLiteral("ok")).toBool());
    QVERIFY(response.value(QStringLiteral("result")).toObject().contains(QStringLiteral("done")));
  }

  void asyncOperationDeadlineRejectsLateSuccess() {
    ReadService service;
    ReadService::Reply delayed;
    QVERIFY(service.listenAsync(endpoint(QStringLiteral("async-timeout.sock")), [&](const QJsonObject &, ReadService::Reply reply) {
      delayed = std::move(reply);
    }, enabledEpoch));
    QLocalSocket client;
    client.connectToServer(service.endpointPath());
    QVERIFY(client.waitForConnected(500));
    const QByteArray wire = frame(request(QStringLiteral("get_status"), service.capability()));
    QCOMPARE(client.write(wire), qint64(wire.size()));
    client.flush();
    QTRY_VERIFY_WITH_TIMEOUT(bool(delayed), 500);
    QTRY_VERIFY_WITH_TIMEOUT(client.bytesAvailable() >= 4, ReadServiceLimits::OperationDeadlineMs + 1000);
    const QByteArray header = client.read(4);
    const auto *b = reinterpret_cast<const uchar *>(header.constData());
    const quint32 length = (quint32(b[0]) << 24) | (quint32(b[1]) << 16) |
                           (quint32(b[2]) << 8) | quint32(b[3]);
    QTRY_VERIFY_WITH_TIMEOUT(client.bytesAvailable() >= qint64(length), 1000);
    const QJsonObject response = QJsonDocument::fromJson(client.read(qint64(length))).object();
    QVERIFY(!response.value(QStringLiteral("ok")).toBool());
    QCOMPARE(response.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(), QStringLiteral("timeout"));
    delayed({{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{{QStringLiteral("stale"), true}}}});
    QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
    QVERIFY(client.readAll().isEmpty());
  }

  void workerReplyAfterServiceDestructionIsIgnored() {
    auto *service = new ReadService;
    QPointer<ReadService> guard(service);
    ReadService::Reply delayed;
    QVERIFY(service->listenAsync(endpoint(QStringLiteral("async-destroy.sock")), [&](const QJsonObject &, ReadService::Reply reply) {
      delayed = std::move(reply);
    }, enabledEpoch));
    QLocalSocket client;
    client.connectToServer(service->endpointPath());
    QVERIFY(client.waitForConnected(500));
    const QByteArray wire = frame(request(QStringLiteral("get_status"), service->capability()));
    QCOMPARE(client.write(wire), qint64(wire.size()));
    client.flush();
    QTRY_VERIFY_WITH_TIMEOUT(bool(delayed), 500);

    std::atomic_bool releaseWorker{false};
    auto lateReply = delayed;
    std::thread worker([&] {
      while (!releaseWorker.load(std::memory_order_acquire)) std::this_thread::yield();
      lateReply({{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{{QStringLiteral("stale"), true}}}});
    });
    delete service;
    QVERIFY(guard.isNull());
    releaseWorker.store(true, std::memory_order_release);
    worker.join();
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QLocalSocket::UnconnectedState, 500);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
    QVERIFY(client.readAll().isEmpty());
  }

  void handlerFailuresDoNotReflectArbitraryText() {
    ReadService service;
    QVERIFY(listen(service, QStringLiteral("failure.sock"), [](const QJsonObject &) {
      return QJsonObject{{QStringLiteral("ok"), false},
                         {QStringLiteral("error"), QJsonObject{{QStringLiteral("code"), QStringLiteral("permission_denied")},
                                                               {QStringLiteral("message"), QStringLiteral("private note contents")},
                                                               {QStringLiteral("markdown"), QStringLiteral("private note contents")}}}};
    }));
    const auto reply = exchange(service.endpointPath(), frame(request(QStringLiteral("read_note"), service.capability(),
                                                                     QStringLiteral("e1"), {{QStringLiteral("path"), QStringLiteral("note.md")}})));
    QVERIFY(!reply.value(QStringLiteral("ok")).toBool());
    const QJsonObject error = reply.value(QStringLiteral("error")).toObject();
    QCOMPARE(error.value(QStringLiteral("code")).toString(), QStringLiteral("permission_denied"));
    QVERIFY(!error.value(QStringLiteral("message")).toString().contains(QStringLiteral("private note contents")));
    QVERIFY(!error.contains(QStringLiteral("markdown")));
  }

  void invalidRequestsAreRejectedBeforeHandler_data() {
    QTest::addColumn<QByteArray>("payload");
    QTest::addColumn<QString>("code");
    auto add = [](const char *tag, QJsonObject object, const char *code) {
      QTest::newRow(tag) << frame(object) << QString::fromLatin1(code);
    };
    auto malformed = request(); malformed.remove(QStringLiteral("id"));
    add("missing-id", malformed, "malformed_request");
    auto longId = request(); longId.insert(QStringLiteral("id"), QString(65, QLatin1Char('x')));
    add("long-id", longId, "malformed_request");
    auto badVersion = request(); badVersion.insert(QStringLiteral("version"), 2);
    add("version", badVersion, "incompatible_version");
    auto badCapability = request(); badCapability.insert(QStringLiteral("capability"), QString(63, QLatin1Char('a')));
    add("capability-shape", badCapability, "malformed_request");
    auto unknown = request(QStringLiteral("write_note"));
    add("unknown-operation", unknown, "unsupported_operation");
    auto args = request(QStringLiteral("get_status")); args.insert(QStringLiteral("arguments"), QJsonObject{{QStringLiteral("surplus"), true}});
    add("status-arguments", args, "malformed_request");
    auto pathArgs = request(QStringLiteral("read_note"), QString(64, QLatin1Char('a')), QStringLiteral("r"), {{QStringLiteral("path"), QStringLiteral("a.md")}, {QStringLiteral("extra"), true}});
    add("read-arguments", pathArgs, "malformed_request");
    add("search-extra-argument", request(QStringLiteral("search_notes"), QString(64, QLatin1Char('a')), QStringLiteral("s"),
        {{QStringLiteral("text"), QStringLiteral("x")}, {QStringLiteral("limit"), 5}, {QStringLiteral("offset"), 1}}), "malformed_request");
    add("search-fractional-limit", request(QStringLiteral("search_notes"), QString(64, QLatin1Char('a')), QStringLiteral("s"),
        {{QStringLiteral("text"), QStringLiteral("x")}, {QStringLiteral("limit"), 1.5}}), "malformed_request");
    add("search-limit-too-large", request(QStringLiteral("search_notes"), QString(64, QLatin1Char('a')), QStringLiteral("s"),
        {{QStringLiteral("text"), QStringLiteral("x")}, {QStringLiteral("limit"), 51}}), "malformed_request");
    add("search-text-too-large", request(QStringLiteral("search_notes"), QString(64, QLatin1Char('a')), QStringLiteral("s"),
        {{QStringLiteral("text"), QString(4097, QLatin1Char('x'))}, {QStringLiteral("limit"), 5}}), "malformed_request");
  }
  void invalidRequestsAreRejectedBeforeHandler() {
    QFETCH(QByteArray, payload);
    QFETCH(QString, code);
    ReadService service;
    int calls = 0;
    QVERIFY(listen(service, QStringLiteral("invalid.sock"), [&](const QJsonObject &) {
      ++calls;
      return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{}}};
    }));
    QByteArray wire = payload;
    if (wire.size() >= 4) {
      const auto *b = reinterpret_cast<const uchar *>(wire.constData());
      const quint32 length = (quint32(b[0]) << 24) | (quint32(b[1]) << 16) |
                             (quint32(b[2]) << 8) | quint32(b[3]);
      auto object = QJsonDocument::fromJson(wire.mid(4, int(length))).object();
      if (object.value(QStringLiteral("capability")).toString() == QStringLiteral("@valid")) {
        object.insert(QStringLiteral("capability"), service.capability());
        wire = frame(object);
      }
    }
    const auto reply = exchange(service.endpointPath(), wire);
    QVERIFY(!reply.value(QStringLiteral("ok")).toBool());
    QCOMPARE(reply.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(), code);
    QCOMPARE(calls, 0);
  }

  void unauthorizedAndUnavailableAccessNeverReachHandler() {
    ReadService service;
    int calls = 0;
    QVERIFY(listen(service, QStringLiteral("auth.sock"), [&](const QJsonObject &) {
      ++calls;
      return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{}}};
    }, []() -> std::optional<quint64> { return std::nullopt; }));
    auto reply = exchange(service.endpointPath(), frame(request(QStringLiteral("get_status"), QString(64, QLatin1Char('b')))));
    QCOMPARE(reply.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(), QStringLiteral("unauthorized"));
    reply = exchange(service.endpointPath(), frame(request(QStringLiteral("get_status"), service.capability())));
    QCOMPARE(reply.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(), QStringLiteral("access_disabled"));
    QCOMPARE(calls, 0);
  }

  void revocationBetweenHandlerAndQueuedDeliverySuppressesSuccess() {
    ReadService service;
    std::optional<quint64> epoch = quint64(1);
    QVERIFY(listen(service, QStringLiteral("epoch.sock"), [&](const QJsonObject &) {
      QMetaObject::invokeMethod(this, [&] { epoch = quint64(2); }, Qt::QueuedConnection);
      return QJsonObject{{QStringLiteral("ok"), true},
                         {QStringLiteral("result"), QJsonObject{{QStringLiteral("markdown"), QStringLiteral("private text")}}}};
    }, [&] { return epoch; }));
    const auto reply = exchange(service.endpointPath(), frame(request(QStringLiteral("get_status"), service.capability())));
    QVERIFY(!reply.value(QStringLiteral("ok")).toBool());
    QCOMPARE(reply.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(), QStringLiteral("grant_changed"));
    QVERIFY(!reply.value(QStringLiteral("result")).toObject().contains(QStringLiteral("markdown")));
  }

  void requestAndResponseCapsAreEnforced() {
    ReadService service;
    int calls = 0;
    QVERIFY(listen(service, QStringLiteral("caps.sock"), [&](const QJsonObject &) {
      ++calls;
      return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{{QStringLiteral("blob"), QString(ReadServiceLimits::MaxResponseBytes, QLatin1Char('x'))}}}};
    }));
    // Reject an oversized declared length before waiting for or buffering its body.
    const quint32 declared = quint32(ReadServiceLimits::MaxRequestBytes + 1);
    QByteArray tooLarge(4, Qt::Uninitialized);
    tooLarge[0] = char(declared >> 24);
    tooLarge[1] = char(declared >> 16);
    tooLarge[2] = char(declared >> 8);
    tooLarge[3] = char(declared);
    const auto oversized = exchangeRaw(service.endpointPath(), tooLarge);
    QVERIFY(oversized.hasHeader);
    QVERIFY(oversized.advertisedLength <= quint32(ReadServiceLimits::MaxResponseBytes));
    QVERIFY(oversized.complete);
    const auto rejectedRequest = QJsonDocument::fromJson(oversized.payload).object();
    QVERIFY(!rejectedRequest.value(QStringLiteral("ok")).toBool());
    QCOMPARE(rejectedRequest.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(), QStringLiteral("oversized_request"));
    const auto response = exchangeRaw(service.endpointPath(), frame(request(QStringLiteral("get_status"), service.capability())));
    QVERIFY(response.hasHeader);
    QVERIFY(response.advertisedLength <= quint32(ReadServiceLimits::MaxResponseBytes));
    QVERIFY(response.complete);
    const auto responseObject = QJsonDocument::fromJson(response.payload).object();
    QVERIFY(!responseObject.value(QStringLiteral("ok")).toBool());
    QCOMPARE(responseObject.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(), QStringLiteral("oversized_response"));
    QCOMPARE(calls, 1);
  }

  void incompleteFrameTimesOutAndServerRemainsAvailable() {
    ReadService service;
    int calls = 0;
    QVERIFY(listen(service, QStringLiteral("deadline.sock"), [&](const QJsonObject &) {
      ++calls;
      return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{}}};
    }));
    QLocalSocket slow;
    slow.connectToServer(service.endpointPath());
    QVERIFY(slow.waitForConnected(500));
    const QByteArray header = QByteArray::fromHex("00000010");
    QCOMPARE(slow.write(header + "{}"), qint64(6));
    slow.flush();
    QTRY_VERIFY_WITH_TIMEOUT(slow.state() == QLocalSocket::UnconnectedState,
                             ReadServiceLimits::FrameDeadlineMs + 1000);
    const auto reply = exchange(service.endpointPath(), frame(request(QStringLiteral("get_status"), service.capability())));
    QVERIFY(reply.value(QStringLiteral("ok")).toBool());
    QCOMPARE(calls, 1);
  }

  void connectionLimitRejectsExcessClientsAndRecovers() {
    ReadService service;
    QVERIFY(listen(service, QStringLiteral("concurrency.sock")));
    std::vector<std::unique_ptr<QLocalSocket>> clients;
    for (int i = 0; i < ReadServiceLimits::MaxConnections; ++i) {
      auto client = std::make_unique<QLocalSocket>();
      client->connectToServer(service.endpointPath());
      QVERIFY(client->waitForConnected(500));
      clients.push_back(std::move(client));
      QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
    }
    QLocalSocket excess;
    excess.connectToServer(service.endpointPath());
    QVERIFY(excess.waitForConnected(500));
    QTRY_VERIFY_WITH_TIMEOUT(excess.state() == QLocalSocket::UnconnectedState, 500);
    clients.clear();
    QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
    const auto reply = exchange(service.endpointPath(), frame(request(QStringLiteral("get_status"), service.capability())));
    QVERIFY(reply.value(QStringLiteral("ok")).toBool());
  }

  void unsafePathsAndLiveEndpointsAreNeverClobbered() {
    ReadService service;
    const QString ordinary = endpoint(QStringLiteral("ordinary"));
    QFile file(ordinary);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write("preserve"), qint64(8));
    file.close();
    QString error;
    QVERIFY(!service.listen(ordinary, [](const QJsonObject &) { return QJsonObject{}; }, enabledEpoch, &error));
    QCOMPARE(QFile(ordinary).size(), qint64(8));
    QVERIFY(service.capability().isEmpty());
    QVERIFY(!service.isListening());
    const QString symlink = endpoint(QStringLiteral("endpoint-link"));
    QVERIFY(QFile::link(ordinary, symlink));
    QVERIFY(!service.listen(symlink, [](const QJsonObject &) { return QJsonObject{}; }, enabledEpoch, &error));
    QVERIFY(QFileInfo(symlink).isSymLink());
    QCOMPARE(QFile(ordinary).size(), qint64(8));

    ReadService owner;
    QVERIFY(listen(owner, QStringLiteral("owner.sock")));
    struct stat before{};
    QCOMPARE(::lstat(qPrintable(owner.endpointPath()), &before), 0);
    ReadService contender;
    QVERIFY(!contender.listen(owner.endpointPath(), [](const QJsonObject &) { return QJsonObject{}; }, enabledEpoch, &error));
    struct stat after{};
    QCOMPARE(::lstat(qPrintable(owner.endpointPath()), &after), 0);
    QCOMPARE(after.st_ino, before.st_ino);
    QVERIFY(contender.capability().isEmpty());
    QVERIFY(owner.isListening());

    const QString stalePath = endpoint(QStringLiteral("stale.sock"));
    const QByteArray nativePath = QFile::encodeName(stalePath);
    const int descriptor = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    QVERIFY(descriptor >= 0);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, nativePath.constData(), size_t(nativePath.size()));
    address.sun_path[nativePath.size()] = '\0';
    const socklen_t addressLength = socklen_t(offsetof(sockaddr_un, sun_path) + size_t(nativePath.size()) + 1);
    QCOMPARE(::bind(descriptor, reinterpret_cast<sockaddr *>(&address), addressLength), 0);
    ::close(descriptor);
    QCOMPARE(::chmod(nativePath.constData(), 0600), 0);
    QVERIFY(QFile::exists(stalePath));
    ReadService staleRecovery;
    QVERIFY(listen(staleRecovery, QStringLiteral("stale.sock")));
    QVERIFY(staleRecovery.isListening());
  }

  void stopDoesNotRemoveAReplacementEndpointFile() {
    ReadService service;
    QVERIFY(listen(service, QStringLiteral("replacement.sock")));
    const QString path = service.endpointPath();
    QVERIFY(QFile::remove(path));
    QFile replacement(path);
    QVERIFY(replacement.open(QIODevice::WriteOnly));
    QCOMPARE(replacement.write("keep this file"), qint64(14));
    replacement.close();
    service.stop();
    QVERIFY(replacement.open(QIODevice::ReadOnly));
    QCOMPARE(replacement.readAll(), QByteArray("keep this file"));
  }

  void accessCallbackCanStopWithoutDispatchingOrKeepingClientAlive() {
    ReadService service;
    int calls = 0;
    QVERIFY(listen(service, QStringLiteral("access-stop.sock"), [&](const QJsonObject &) {
      ++calls;
      return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{}}};
    }, [&]() -> std::optional<quint64> {
      service.stop();
      return quint64(1);
    }));
    const auto reply = exchangeRaw(service.endpointPath(), frame(request(QStringLiteral("get_status"), service.capability())));
    QVERIFY(!reply.hasHeader);
    QCOMPARE(calls, 0);
    QVERIFY(!service.isListening());
  }

  void stopClosesPendingClientsAndInvalidatesQueuedCallbacks() {
    auto *service = new ReadService;
    QPointer<ReadService> guard(service);
    QVERIFY(listen(*service, QStringLiteral("stop.sock"), [service](const QJsonObject &) {
      QMetaObject::invokeMethod(service, [service] {
        service->stop();
        service->deleteLater();
      }, Qt::QueuedConnection);
      return QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{}}};
    }));
    const QString path = service->endpointPath();
    QLocalSocket client;
    client.connectToServer(path);
    QVERIFY(client.waitForConnected(500));
    const QByteArray requestFrame = frame(request(QStringLiteral("get_status"), service->capability()));
    QCOMPARE(client.write(requestFrame), qint64(requestFrame.size()));
    client.flush();
    QTRY_VERIFY_WITH_TIMEOUT(guard.isNull(), 1000);
    QTRY_COMPARE_WITH_TIMEOUT(client.state(), QLocalSocket::UnconnectedState, 1000);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
    const QByteArray afterStop = client.readAll();
    QVERIFY(afterStop.isEmpty());
    QVERIFY(!QFile::exists(path));
  }
};

QTEST_GUILESS_MAIN(ReadServiceTest)
#include "platform_test_read_service.moc"
