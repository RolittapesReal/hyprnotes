#include "app_test_util.h"
#include "read_facade.h"
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QLocalSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QTest>
#include <QSignalSpy>
#include <QtEndian>
#include <cstring>

using namespace apptest;
using namespace hn::app;

namespace {
QJsonObject exchangePayload(AppController &controller, const QByteArray &payload) {
    QByteArray frame(4, '\0');
    const quint32 length = qToBigEndian<quint32>(quint32(payload.size()));
    std::memcpy(frame.data(), &length, sizeof(length));
    frame += payload;

    QLocalSocket socket;
    socket.connectToServer(controller.readServiceEndpoint());
    if (!socket.waitForConnected(1000)) return {};
    if (socket.write(frame) != frame.size() || !socket.waitForBytesWritten(1000)) return {};
    auto waitFor = [&socket](qint64 bytes) {
        QElapsedTimer deadline;
        deadline.start();
        while (socket.bytesAvailable() < bytes && socket.state() != QLocalSocket::UnconnectedState
               && deadline.elapsed() < 1500)
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return socket.bytesAvailable() >= bytes;
    };
    if (!waitFor(4)) return {};
    if (socket.bytesAvailable() < 4) return {};
    const QByteArray header = socket.read(4);
    quint32 responseLength = 0;
    std::memcpy(&responseLength, header.constData(), sizeof(responseLength));
    responseLength = qFromBigEndian(responseLength);
    if (responseLength > hn::platform::ReadServiceLimits::MaxResponseBytes) return {};
    if (!waitFor(responseLength)) return {};
    const QByteArray response = socket.read(responseLength);
    const auto document = QJsonDocument::fromJson(response);
    return document.isObject() ? document.object() : QJsonObject{};
}

QJsonObject exchange(AppController &controller, const QJsonObject &body) {
    return exchangePayload(controller, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

QJsonObject request(AppController &controller, const QString &id, const QString &operation,
                    const QJsonObject &arguments = {}) {
    return {{QStringLiteral("version"), 1}, {QStringLiteral("id"), id},
            {QStringLiteral("capability"), controller.readServiceCapability()},
            {QStringLiteral("operation"), operation}, {QStringLiteral("arguments"), arguments}};
}

bool prepareEndpointParent(const QString &endpoint) {
    const QString parent = QFileInfo(endpoint).absolutePath();
    return QDir().mkpath(parent) && QFile::setPermissions(parent, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                                                   | QFileDevice::ExeOwner);
}
}

class AppReadServiceTest final : public QObject {
    Q_OBJECT
private slots:
    void discoveryPublishedOnlyWhileGrantedAndRotatesAcrossRestart() {
        Lib lib;
        lib.write("note.md", "original\n");
        auto options=lib.opts();
        options.readServiceEndpoint=lib.dir.filePath("runtime/read.sock");
        options.readServiceDescriptor=lib.dir.filePath("runtime/connection.json");
        QString capability;
        {
            AppController controller(options);
            QVERIFY(!QFile::exists(options.readServiceDescriptor));
            QCOMPARE(controller.setReadAccessEnabled(true),ReadError::None);
            QFile file(options.readServiceDescriptor); QVERIFY(file.open(QIODevice::ReadOnly));
            const auto descriptor=QJsonDocument::fromJson(file.readAll()).object();
            capability=descriptor.value("capability").toString();
            QCOMPARE(capability,controller.readServiceCapability());
            QCOMPARE(descriptor.value("endpoint").toString(),controller.readServiceEndpoint());
        }
        QVERIFY(!QFile::exists(options.readServiceDescriptor));
        {
            AppController controller(options);
            QVERIFY(controller.readAccessStatus().accessEnabled);
            QVERIFY(QFile::exists(options.readServiceDescriptor));
            QVERIFY(capability!=controller.readServiceCapability());
            QSignalSpy changed(&controller,&AppController::readAccessChanged);
            QCOMPARE(controller.setReadAccessEnabled(false),ReadError::None);
            QCOMPARE(changed.count(),1);
            QVERIFY(!QFile::exists(options.readServiceDescriptor));
        }
    }

    void ordinaryControllerHasNoReadServiceOrLazyIndex() {
        Lib lib;
        lib.write("note.md", "private bytes\n");
        AppController controller(lib.opts());

        QVERIFY(controller.readServiceEndpoint().isEmpty());
        QVERIFY(controller.readServiceCapability().isEmpty());
        QVERIFY(!controller.hasIndex());
        QVERIFY(!controller.readAccessStatus().accessEnabled);
    }

    void explicitEndpointServesEnabledStatusAndExactNoteSnapshot() {
        Lib lib;
        lib.write("draft.md", "on disk\n");
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(prepareEndpointParent(options.readServiceEndpoint));
        AppController controller(options);

        QVERIFY(controller.readServiceEndpoint().isEmpty());
        QVERIFY(controller.readServiceCapability().isEmpty());
        QVERIFY(!controller.hasIndex());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QVERIFY(!controller.readServiceEndpoint().isEmpty());
        const QString firstCapability = controller.readServiceCapability();
        QCOMPARE(firstCapability.size(), 64);
        QVERIFY(controller.readAccessStatus().accessEnabled);
        const auto disk = controller.readNoteForAssistant("draft.md");
        QVERIFY(disk.ok);
        QCOMPARE(disk.snapshot.bytes, QByteArray("on disk\n"));
        QCOMPARE(disk.snapshot.source, ReadSnapshot::Source::Disk);

        auto *session = controller.openSticky("draft.md");
        QVERIFY(session);
        session->setTiming({60000, 60000});
        QVERIFY(session->editor()->setMode(hn::editor::Mode::Source));
        const QByteArray draft("unsaved snapshot\n");
        session->editor()->sourceEdit()->setPlainText(QString::fromUtf8(draft));
        const auto open = controller.readNoteForAssistant("draft.md");
        QVERIFY(open.ok);
        QCOMPARE(open.snapshot.source, ReadSnapshot::Source::OpenSession);
        QCOMPARE(open.snapshot.bytes, draft);
        QVERIFY(open.snapshot.token != disk.snapshot.token);
    }

    void ownedEndpointReturnsTypedStatusExactDraftAndSanitizedErrors() {
        Lib lib;
        const QByteArray original("original\n");
        const QByteArray malformedUtf8 = QByteArray("secret") + QByteArray(1, char(0xff)) + QByteArray("bytes");
        lib.write("draft.md", original);
        lib.write("bad.md", malformedUtf8);
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(prepareEndpointParent(options.readServiceEndpoint));
        AppController controller(options);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);

        const QJsonObject status = exchange(controller, request(controller, "s-1", "get_status"));
        QCOMPARE(status.value(QStringLiteral("version")).toInt(), 1);
        QCOMPARE(status.value(QStringLiteral("id")).toString(), QStringLiteral("s-1"));
        QVERIFY(status.value(QStringLiteral("ok")).toBool());
        const QJsonObject statusResult = status.value(QStringLiteral("result")).toObject();
        QCOMPARE(statusResult.value(QStringLiteral("appVersion")).toString(), QStringLiteral(HN_VERSION));
        QCOMPARE(statusResult.value(QStringLiteral("accessMode")).toString(), QStringLiteral("read_only"));
        QCOMPARE(statusResult.value(QStringLiteral("indexState")).toString(), QStringLiteral("not_started"));
        QVERIFY(statusResult.value(QStringLiteral("runtimeEpoch")).isString());
        QVERIFY(statusResult.value(QStringLiteral("limits")).isObject());
        QVERIFY(!controller.hasIndex());

        auto *session = controller.openSticky("draft.md");
        QVERIFY(session);
        session->setTiming({60000, 60000});
        QVERIFY(session->editor()->setMode(hn::editor::Mode::Source));
        const QByteArray expected("Unsaved π note\n");
        session->editor()->sourceEdit()->setPlainText(QString::fromUtf8(expected));
        const QJsonObject read = exchange(controller, request(controller, "r-1", "read_note",
                                                               {{QStringLiteral("path"), QStringLiteral("draft.md")}}));
        QVERIFY(read.value(QStringLiteral("ok")).toBool());
        QCOMPARE(read.value(QStringLiteral("id")).toString(), QStringLiteral("r-1"));
        const QJsonObject readResult = read.value(QStringLiteral("result")).toObject();
        QCOMPARE(readResult.value(QStringLiteral("path")).toString(), QStringLiteral("draft.md"));
        QCOMPARE(readResult.value(QStringLiteral("source")).toString(), QStringLiteral("open_session"));
        QCOMPARE(readResult.value(QStringLiteral("saveState")).toString(), QStringLiteral("dirty"));
        QCOMPARE(readResult.value(QStringLiteral("markdown")).toString().toUtf8(), expected);
        QVERIFY(QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(
                    readResult.value(QStringLiteral("revision")).toString()).hasMatch());

        const QJsonObject invalidUtf8 = exchange(controller, request(controller, "r-2", "read_note",
            {{QStringLiteral("path"), QStringLiteral("bad.md")}}));
        QVERIFY(!invalidUtf8.value(QStringLiteral("ok")).toBool());
        QCOMPARE(invalidUtf8.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_utf8"));
        QVERIFY(!QJsonDocument(invalidUtf8).toJson().contains("secret"));
        QVERIFY(!invalidUtf8.contains(QStringLiteral("result")));

        const QJsonObject unsupported = exchange(controller, request(controller, "x-1", "write_note",
            {{QStringLiteral("path"), QStringLiteral("draft.md")}, {QStringLiteral("markdown"), QStringLiteral("secret")}}));
        QVERIFY(!unsupported.value(QStringLiteral("ok")).toBool());
        QCOMPARE(unsupported.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("unsupported_operation"));
        QVERIFY(!unsupported.contains(QStringLiteral("result")));
        QVERIFY(!QJsonDocument(unsupported).toJson().contains("secret"));
    }

    void writeProtocolRejectsMalformedFieldsAndUtf16BeforeFacadeConversion() {
        Lib lib;
        lib.write("note.md", "unchanged\n");
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(prepareEndpointParent(options.readServiceEndpoint));
        AppController controller(options);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);

        const QString prefix = QStringLiteral("{\"version\":1,\"id\":\"wire\",\"capability\":\"")
            + controller.readServiceCapability()
            + QStringLiteral("\",\"operation\":\"create_note\",\"arguments\":");
        const auto raw = [&](const QByteArray &arguments) {
            return exchangePayload(controller, prefix.toUtf8() + arguments + '}');
        };

        const QJsonObject missing = raw(QByteArrayLiteral("{\"title\":\"x\",\"content\":\"x\",\"operationId\":\"00000000-0000-4000-8000-000000000001\"}"));
        QVERIFY(!missing.value(QStringLiteral("ok")).toBool());
        QCOMPARE(missing.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("malformed_request"));
        const QJsonObject extra = raw(QByteArrayLiteral("{\"title\":\"x\",\"content\":\"x\",\"operationId\":\"00000000-0000-4000-8000-000000000001\",\"writeEpoch\":\"00000000-0000-4000-8000-000000000002\",\"extra\":true}"));
        QVERIFY(!extra.value(QStringLiteral("ok")).toBool());
        QCOMPARE(extra.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("malformed_request"));

        for (const QByteArray &invalid : {
                 QByteArrayLiteral("{\"title\":\"\\uD800\",\"content\":\"x\",\"operationId\":\"00000000-0000-4000-8000-000000000001\",\"writeEpoch\":\"00000000-0000-4000-8000-000000000002\"}"),
                 QByteArrayLiteral("{\"title\":\"x\",\"content\":\"\\uD800\",\"operationId\":\"00000000-0000-4000-8000-000000000001\",\"writeEpoch\":\"00000000-0000-4000-8000-000000000002\"}"),
             }) {
            const QJsonObject refused = raw(invalid);
            QVERIFY(!refused.value(QStringLiteral("ok")).toBool());
            QCOMPARE(refused.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                     QStringLiteral("invalid_utf16"));
        }

        const QByteArray invalidPath = QByteArrayLiteral("{\"path\":\"\\uD800.md\",\"content\":\"x\",\"writeRevision\":\"")
            + QByteArray(64, '0') + QByteArrayLiteral("\",\"operationId\":\"00000000-0000-4000-8000-000000000001\",\"writeEpoch\":\"00000000-0000-4000-8000-000000000002\"}");
        const QByteArray pathPrefix = QByteArrayLiteral("{\"version\":1,\"id\":\"wire\",\"capability\":\"")
            + controller.readServiceCapability().toLatin1()
            + QByteArrayLiteral("\",\"operation\":\"append_note\",\"arguments\":");
        const QJsonObject badPath = exchangePayload(controller, pathPrefix + invalidPath + '}');
        QVERIFY(!badPath.value(QStringLiteral("ok")).toBool());
        QCOMPARE(badPath.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("invalid_utf16"));

        const QJsonObject valid = raw(QByteArrayLiteral("{\"title\":\"allowed\",\"content\":\"safe\",\"operationId\":\"00000000-0000-4000-8000-000000000001\",\"writeEpoch\":\"00000000-0000-4000-8000-000000000002\"}"));
        QVERIFY(!valid.value(QStringLiteral("ok")).toBool());
        QCOMPARE(valid.value(QStringLiteral("error")).toObject().value(QStringLiteral("code")).toString(),
                 QStringLiteral("editing_disabled"));
        QFile file(lib.notes + QStringLiteral("/note.md"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("unchanged\n"));
    }

    void persistedGrantRestartsWithRotatedCapabilityAndRevocationStopsEndpoint() {
        Lib lib;
        const QString endpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(prepareEndpointParent(endpoint));
        QString oldCapability;
        {
            auto options = lib.opts();
            options.readServiceEndpoint = endpoint;
            AppController controller(options);
            QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
            oldCapability = controller.readServiceCapability();
            QVERIFY(!oldCapability.isEmpty());
            QVERIFY(!controller.readServiceEndpoint().isEmpty());
        }
        {
            auto options = lib.opts();
            options.readServiceEndpoint = endpoint;
            AppController controller(options);
            QVERIFY(controller.readAccessStatus().accessEnabled);
            QVERIFY(!controller.readServiceEndpoint().isEmpty());
            QVERIFY(!controller.readServiceCapability().isEmpty());
            QVERIFY(controller.readServiceCapability() != oldCapability);
            QCOMPARE(controller.setReadAccessEnabled(false), ReadError::None);
            QVERIFY(controller.readServiceEndpoint().isEmpty());
            QVERIFY(controller.readServiceCapability().isEmpty());
            QVERIFY(!controller.readAccessStatus().accessEnabled);
        }
    }

    void unrelatedSettingsRetainGrantButLibraryChangesRevokeBeforeSwitch() {
        Lib lib;
        QDir().mkpath(lib.dir.filePath("other"));
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(prepareEndpointParent(options.readServiceEndpoint));
        AppController controller(options);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);

        auto appearance = controller.settings();
        appearance.fontSize = 17;
        controller.applySettings(appearance, controller.prefs());
        QVERIFY(controller.readAccessStatus().accessEnabled);

        auto changed = controller.settings();
        changed.notesFolder = lib.dir.filePath("other");
        controller.applySettings(changed, controller.prefs());
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(controller.readServiceEndpoint().isEmpty());
        QVERIFY(!controller.hasIndex());
    }

    void pendingFolderChangeAndAToBToARevokeGrantImmediately() {
        Lib lib;
        lib.write("open.md", "keep open\n");
        QDir().mkpath(lib.dir.filePath("other"));
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(prepareEndpointParent(options.readServiceEndpoint));
        AppController controller(options);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QVERIFY(controller.openSticky("open.md"));

        auto changed = controller.settings();
        changed.notesFolder = lib.dir.filePath("other");
        controller.applySettings(changed, controller.prefs());
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(controller.readServiceCapability().isEmpty());

        changed.notesFolder = lib.notes;
        controller.applySettings(changed, controller.prefs());
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(controller.readServiceEndpoint().isEmpty());
        QVERIFY(!controller.setNotesFolder(lib.dir.filePath("other")));
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(controller.setNotesFolder(lib.notes));
        QVERIFY(!controller.readAccessStatus().accessEnabled);
    }

    void configWatcherRevokesEvenWhenOpenSessionDefersRepositorySwitch() {
        Lib lib;
        lib.write("open.md", "keep open\n");
        QDir().mkpath(lib.dir.filePath("other"));
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(prepareEndpointParent(options.readServiceEndpoint));
        AppController controller(options);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QVERIFY(controller.openSticky("open.md"));

        auto external = controller.settings();
        external.notesFolder = lib.dir.filePath("other");
        hn::theme::Config externalConfig(lib.cfg);
        QVERIFY(externalConfig.save(external));
        QTRY_VERIFY(!controller.readAccessStatus().accessEnabled);
        QCOMPARE(controller.notesRoot(), QDir::cleanPath(QFileInfo(lib.notes).absoluteFilePath()));
        QVERIFY(controller.readServiceEndpoint().isEmpty());
    }

    void listenerStartupFailureRevokesPersistedAuthorization() {
        Lib lib;
        auto options = lib.opts();
        options.readServiceEndpoint = lib.dir.filePath("missing-parent/read.sock");
        AppController controller(options);

        QVERIFY(controller.setReadAccessEnabled(true) != ReadError::None);
        QVERIFY(!controller.readAccessStatus().accessEnabled);
        QVERIFY(controller.readServiceEndpoint().isEmpty());
        QVERIFY(controller.readServiceCapability().isEmpty());
        QVERIFY(!controller.readNoteForAssistant("note.md").ok);
    }
};

QTEST_MAIN(AppReadServiceTest)
#include "app_read_service_test.moc"
