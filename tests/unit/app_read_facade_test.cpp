#include "app_test_util.h"
#include "read_facade.h"
#include "write_facade.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>

using namespace apptest;
using namespace hn::app;

namespace {
class PermissionRestore {
public:
    explicit PermissionRestore(QString path) : m_path(std::move(path)), m_permissions(QFile::permissions(m_path)) {}
    ~PermissionRestore() { if (!m_path.isEmpty()) QFile::setPermissions(m_path, m_permissions); }
private:
    QString m_path;
    QFileDevice::Permissions m_permissions;
};

QString grantPath(const Lib &lib) { return lib.dir.filePath("state/mcp-read-grant.json"); }
bool makePrivateParent(const QString &endpoint) {
    const QString parent = QFileInfo(endpoint).absolutePath();
    return QDir().mkpath(parent) && QFile::setPermissions(parent,
        QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
}
QJsonObject successBody() {
    return {{QStringLiteral("ok"), true}, {QStringLiteral("result"), QJsonObject{}}};
}
}

class AppReadFacadeTest final : public QObject {
    Q_OBJECT
private slots:
    void accessStartsDisabledAndGrantPersistsUntilRevoked() {
        Lib lib;
        lib.write("note.md", "disk\n");
        const QString store = grantPath(lib);
        QByteArray priorToken;
        {
            AppController controller(lib.opts());
            ReadFacade facade(controller, store);
            QVERIFY(!facade.getStatus().accessEnabled);
            QCOMPARE(facade.getStatus().indexState, QStringLiteral("not_started"));
            QVERIFY(!controller.hasIndex());
            QVERIFY(!facade.readNote("note.md").ok);
            QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
            QVERIFY(facade.getStatus().accessEnabled);
            priorToken = facade.readNote("note.md").snapshot.token;
        }
        {
            AppController controller(lib.opts());
            ReadFacade facade(controller, store);
            QVERIFY(facade.getStatus().accessEnabled);
            const auto restarted = facade.readNote("note.md");
            QVERIFY(restarted.ok);
            QVERIFY(priorToken != restarted.snapshot.token);

            QTemporaryDir otherRoot;
            auto options = lib.opts();
            options.notesDir = otherRoot.filePath("notes");
            QVERIFY(QDir().mkpath(options.notesDir));
            AppController otherController(options);
            ReadFacade otherFacade(otherController, store);
            QVERIFY(!otherFacade.getStatus().accessEnabled);

            QCOMPARE(facade.setReadAccessEnabled(false), ReadError::None);
        }
        {
            AppController controller(lib.opts());
            ReadFacade facade(controller, store);
            QVERIFY(!facade.getStatus().accessEnabled);
        }
    }

    void writeGrantStartsDisabledAndPersistsOnlyForSameRootWithFreshEpoch() {
        Lib lib;
        const QString store = lib.dir.filePath("state/mcp-write-grant.json");
        QString firstEpoch;
        {
            auto options = lib.opts();
            options.stateDir = lib.dir.filePath("state");
            AppController controller(options);
            WriteFacade &facade = controller.writeFacade();
            QVERIFY(!facade.getStatus().accessEnabled);
            const auto readGrant = controller.setReadAccessEnabled(true);
            QCOMPARE(readGrant, ReadError::None);
            QVERIFY(facade.setWriteAccessEnabled(true) == ReadError::None);
            const auto status = facade.getStatus();
            QVERIFY(status.accessEnabled);
            QVERIFY(!status.epoch.isEmpty());
            firstEpoch = status.epoch;
            const auto permit = facade.commitPermit();
            QVERIFY(permit);
            QVERIFY(permit->load());
        }
        {
            auto options = lib.opts();
            options.stateDir = lib.dir.filePath("state");
            AppController controller(options);
            WriteFacade &facade = controller.writeFacade();
            const auto status = facade.getStatus();
            QVERIFY(status.accessEnabled);
            QVERIFY(!status.epoch.isEmpty());
            QVERIFY(status.epoch != firstEpoch);
            auto permit = facade.commitPermit();
            QVERIFY(permit && permit->load());
            QCOMPARE(controller.setReadAccessEnabled(false), ReadError::None);
            QVERIFY(!permit->load());
            QVERIFY(!facade.getStatus().accessEnabled);
        }
        QTemporaryDir other;
        QVERIFY(QDir().mkpath(other.filePath("notes")));
        auto options = lib.opts();
        options.stateDir = lib.dir.filePath("state");
        options.notesDir = other.filePath("notes");
        AppController otherController(options);
        WriteFacade &otherFacade = otherController.writeFacade();
        QVERIFY(!otherFacade.getStatus().accessEnabled);
    }

    void writeGrantRequiresReadAndRootLifecycleRevokesIt() {
        Lib lib;
        lib.write("a.md", "root-bound\n");
        QTemporaryDir other;
        QVERIFY(QDir().mkpath(other.filePath("notes")));
        AppController controller(lib.opts());
        WriteFacade &facade = controller.writeFacade();
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::Disabled);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);
        const auto rootBound = controller.readNoteForAssistant("a.md");
        QVERIFY(!rootBound.snapshot.writeRevision.isEmpty());
        const QString originalEpoch = facade.getStatus().epoch;
        auto permit = facade.commitPermit();
        QVERIFY(permit && permit->load());

        auto changed = controller.settings();
        changed.notesFolder = other.filePath("notes");
        controller.applySettings(changed, controller.prefs());
        QVERIFY(!permit->load());
        QVERIFY(!facade.getStatus().accessEnabled);
        QVERIFY(facade.getStatus().epoch != originalEpoch);
        QVERIFY(!facade.validateWriteRevision("a.md", rootBound.snapshot.writeRevision).has_value());

        changed.notesFolder = lib.notes;
        controller.applySettings(changed, controller.prefs());
        QVERIFY(!facade.getStatus().accessEnabled); // A-B-A must not restore consent.
        QVERIFY(!facade.validateWriteRevision("a.md", rootBound.snapshot.writeRevision).has_value());
        AppController returned(lib.opts());
        QVERIFY(!returned.writeFacade().getStatus().accessEnabled);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(controller.setWriteAccessEnabled(true), ReadError::None);
        QVERIFY(!facade.validateWriteRevision("a.md", rootBound.snapshot.writeRevision).has_value());
    }

    void writeRevisionIsSeparateFromReadTokenAndTracksSecureDiskSnapshot() {
        Lib lib;
        lib.write("a.md", "original\n");
        AppController controller(lib.opts());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        auto beforeWriteGrant = controller.readNoteForAssistant("a.md");
        QVERIFY(beforeWriteGrant.ok);
        QVERIFY(beforeWriteGrant.snapshot.writeRevision.isEmpty());

        QCOMPARE(controller.setWriteAccessEnabled(true), ReadError::None);
        const auto captured = controller.readNoteForAssistant("a.md");
        QVERIFY(captured.ok);
        QVERIFY(!captured.snapshot.writeRevision.isEmpty());
        QCOMPARE(captured.snapshot.token, beforeWriteGrant.snapshot.token);
        const auto validated = controller.writeFacade().validateWriteRevision(
            "a.md", captured.snapshot.writeRevision);
        QVERIFY(validated.has_value());
        QCOMPARE(validated->disk.bytes, captured.snapshot.bytes);

        auto mismatched = captured.snapshot;
        mismatched.bytes.append("unreturned");
        QVERIFY(controller.writeFacade().captureWriteRevision("a.md", mismatched).isEmpty());
        QVERIFY(!controller.writeFacade().validateWriteRevision("a.md", QByteArray(1024 * 1024, 'x')).has_value());

        lib.write("a.md", "external\n");
        QVERIFY(!controller.writeFacade().validateWriteRevision(
                     "a.md", captured.snapshot.writeRevision).has_value());

        QVERIFY(QFile::rename(lib.notes + "/a.md", lib.notes + "/held-old-inode.md"));
        lib.write("a.md", "original\n"); // same bytes, new inode
        QVERIFY(!controller.writeFacade().validateWriteRevision(
                     "a.md", captured.snapshot.writeRevision).has_value());

        const auto current = controller.readNoteForAssistant("a.md");
        QVERIFY(!current.snapshot.writeRevision.isEmpty());
        QVERIFY(!controller.writeFacade().validateWriteRevision("a.md", QByteArray("tampered" )).has_value());
        QVERIFY(!controller.writeFacade().validateWriteRevision(
                     "a.md", current.snapshot.writeRevision + QByteArray("x")).has_value());
        QVERIFY(QFile::remove(lib.notes + "/a.md"));
        QVERIFY(!controller.writeFacade().validateWriteRevision(
                     "a.md", current.snapshot.writeRevision).has_value());
    }

    void writeRevisionIsRetiredAcrossControllerRestart() {
        Lib lib;
        lib.write("a.md", "same bytes\n");
        auto options = lib.opts();
        options.stateDir = lib.dir.filePath("state");
        QByteArray oldRevision;
        {
            AppController controller(options);
            QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
            QCOMPARE(controller.setWriteAccessEnabled(true), ReadError::None);
            oldRevision = controller.readNoteForAssistant("a.md").snapshot.writeRevision;
            QVERIFY(!oldRevision.isEmpty());
        }
        AppController restarted(options);
        QVERIFY(restarted.writeAccessStatus().accessEnabled);
        QVERIFY(!restarted.writeFacade().validateWriteRevision("a.md", oldRevision).has_value());
    }

    void writeRevisionTracksOpenEditorAndGrantEpoch() {
        Lib lib;
        lib.write("a.md", "original\n");
        AppController controller(lib.opts());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(controller.setWriteAccessEnabled(true), ReadError::None);
        auto *session = controller.openInOrganizer("a.md");
        QVERIFY(session);
        const auto captured = controller.readNoteForAssistant("a.md");
        QVERIFY(captured.ok);
        QVERIFY(!captured.snapshot.writeRevision.isEmpty());
        QVERIFY(controller.writeFacade().validateWriteRevision(
                    "a.md", captured.snapshot.writeRevision).has_value());

        session->editor()->insertMarkdown(QStringLiteral("edited"), false);
        QVERIFY(!controller.writeFacade().validateWriteRevision(
                     "a.md", captured.snapshot.writeRevision).has_value());

        const auto fresh = controller.readNoteForAssistant("a.md");
        QVERIFY(!fresh.snapshot.writeRevision.isEmpty());
        QVERIFY(controller.writeFacade().validateWriteRevision(
                    "a.md", fresh.snapshot.writeRevision).has_value());
        lib.write("a.md", "external while open\n");
        QVERIFY(!controller.writeFacade().validateWriteRevision(
                     "a.md", fresh.snapshot.writeRevision).has_value());
        const auto newEpochRevision = controller.readNoteForAssistant("a.md");
        QVERIFY(!newEpochRevision.snapshot.writeRevision.isEmpty());
        QCOMPARE(controller.setWriteAccessEnabled(false), ReadError::None);
        QVERIFY(!controller.writeFacade().validateWriteRevision(
                     "a.md", newEpochRevision.snapshot.writeRevision).has_value());
    }

    void writeRevokeRetiresEpochAndMalformedGrantFailsClosed() {
        Lib lib;
        const QString store = lib.dir.filePath("state/mcp-write-grant.json");
        AppController controller(lib.opts());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        WriteFacade &facade = controller.writeFacade();
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);
        const QString oldEpoch = facade.getStatus().epoch;
        QCOMPARE(facade.setWriteAccessEnabled(false), ReadError::None);
        QVERIFY(!facade.getStatus().accessEnabled);
        QVERIFY(facade.getStatus().epoch != oldEpoch);
        QVERIFY(QFile::remove(store));
        QVERIFY(QDir().mkpath(QFileInfo(store).absolutePath()));
        QFile malformed(store);
        QVERIFY(malformed.open(QIODevice::WriteOnly));
        QCOMPARE(malformed.write("{malformed"), qint64(10));
        malformed.close();
        QVERIFY(QFile::setPermissions(store, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        AppController restoredController(lib.opts());
        QVERIFY(!restoredController.writeFacade().getStatus().accessEnabled);
    }

    void staleEnabledWriteGrantIsRetiredWhenConfiguredRootDiffers() {
        Lib lib;
        auto originalOptions = lib.opts();
        QString libraryId;
        {
            AppController original(originalOptions);
            QCOMPARE(original.setReadAccessEnabled(true), ReadError::None);
            QCOMPARE(original.setWriteAccessEnabled(true), ReadError::None);
            libraryId = original.readAccessStatus().libraryId;
            QVERIFY(!libraryId.isEmpty());
        }

        const QString otherRoot = lib.dir.filePath("other-notes");
        QVERIFY(QDir().mkpath(otherRoot));
        auto otherOptions = originalOptions;
        otherOptions.notesDir = otherRoot;
        AppController other(otherOptions);
        QVERIFY(!other.writeAccessStatus().accessEnabled);
        QFile store(lib.state + QStringLiteral("/mcp-write-grant.json"));
        QVERIFY(store.open(QIODevice::ReadOnly));
        const QJsonObject retired = QJsonDocument::fromJson(store.readAll()).object();
        QVERIFY(retired.value(QStringLiteral("libraryId")).toString() == libraryId);
        QVERIFY(!retired.value(QStringLiteral("enabled")).toBool());

        AppController returned(originalOptions);
        QVERIFY(!returned.writeAccessStatus().accessEnabled);
    }

    void emptyLibraryIdEnabledMarkerIsRetired() {
        Lib lib;
        AppController setup(lib.opts());
        QCOMPARE(setup.setReadAccessEnabled(true), ReadError::None);
        const QString path = lib.state + QStringLiteral("/mcp-write-grant.json");
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QFile marker(path);
        QVERIFY(marker.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray raw = QJsonDocument(QJsonObject{
            {QStringLiteral("version"), 1}, {QStringLiteral("enabled"), true}, {QStringLiteral("libraryId"), QString()}}
        ).toJson(QJsonDocument::Compact);
        QCOMPARE(marker.write(raw), qint64(raw.size()));
        marker.close();
        QVERIFY(QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        AppController restored(lib.opts());
        QVERIFY(!restored.writeAccessStatus().accessEnabled);
        QFile check(path);
        QVERIFY(check.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(check.readAll()).object();
        QVERIFY(saved.contains(QStringLiteral("enabled")));
        QVERIFY(!saved.value(QStringLiteral("enabled")).toBool());
    }

    void staleGrantPersistenceFailureReportsAfterStartup() {
        Lib lib;
        auto originalOptions = lib.opts();
        {
            AppController original(originalOptions);
            QCOMPARE(original.setReadAccessEnabled(true), ReadError::None);
            QCOMPARE(original.setWriteAccessEnabled(true), ReadError::None);
        }
        const QString otherRoot = lib.dir.filePath("other-notes");
        QVERIFY(QDir().mkpath(otherRoot));
        auto otherOptions = originalOptions;
        otherOptions.notesDir = otherRoot;
        PermissionRestore restore(lib.state);
        QVERIFY(QFile::setPermissions(lib.state, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        {
            AppController other(otherOptions);
            QSignalSpy errors(&other, &AppController::errorOccurred);
            QTRY_VERIFY_WITH_TIMEOUT(!errors.isEmpty(), 1000);
            bool reported = false;
            for (const auto &args : errors)
                reported = reported || args.value(0).toString().contains(QStringLiteral("revocation could not be saved"));
            QVERIFY(reported);
        }
    }

    void writePermitIsInvalidatedImmediatelyOnExplicitRevokeAndReadOff() {
        Lib lib;
        AppController controller(lib.opts());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        WriteFacade &facade = controller.writeFacade();
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);
        auto permit = facade.commitPermit();
        QVERIFY(permit && permit->load());
        QCOMPARE(facade.setWriteAccessEnabled(false), ReadError::None);
        QVERIFY(!permit->load());
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);
        permit = facade.commitPermit();
        QVERIFY(permit && permit->load());
        QCOMPARE(controller.setReadAccessEnabled(false), ReadError::None);
        QVERIFY(!permit->load());
        QVERIFY(!facade.getStatus().accessEnabled);
    }

    void writeGrantPersistenceFailureFailsClosedIncludingRevoke() {
        Lib lib;
        const QString writeStore = lib.state + QStringLiteral("/mcp-write-grant.json");
        QVERIFY(QDir().mkpath(writeStore));
        AppController controller(lib.opts());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        WriteFacade &facade = controller.writeFacade();
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::PersistenceFailure);
        QVERIFY(!facade.getStatus().accessEnabled);
        QVERIFY(QDir().rmdir(writeStore));
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);
        auto permit = facade.commitPermit();
        QVERIFY(permit && permit->load());
        QVERIFY(QFile::remove(writeStore));
        QVERIFY(QDir().mkpath(writeStore));
        QCOMPARE(facade.setWriteAccessEnabled(false), ReadError::PersistenceFailure);
        QVERIFY(!permit->load());
        QVERIFY(!facade.getStatus().accessEnabled);
    }

    void failedRevokeCanBeRetriedAndStaysDisabledAfterRestart() {
        Lib lib;
        auto options = lib.opts();
        options.stateDir = lib.dir.filePath("state");
        AppController controller(options);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        WriteFacade &facade = controller.writeFacade();
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);
        const QString store = lib.state + QStringLiteral("/mcp-write-grant.json");
        QVERIFY(QFile::remove(store));
        QVERIFY(QDir().mkpath(store));
        QCOMPARE(facade.setWriteAccessEnabled(false), ReadError::PersistenceFailure);
        QVERIFY(QDir().rmdir(store));
        QCOMPARE(facade.setWriteAccessEnabled(false), ReadError::None);
        AppController restarted(options);
        QVERIFY(!restarted.writeFacade().getStatus().accessEnabled);
    }

    void inodeReplacementAndUnsafeGrantStoreFailClosed() {
        Lib lib;
        lib.write("note.md", "x\n");
        auto options = lib.opts();
        AppController controller(options);
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        WriteFacade &facade = controller.writeFacade();
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);
        auto permit = facade.commitPermit();
        QVERIFY(permit && permit->load());
        const QString root = lib.notes;
        const QString parked = lib.dir.filePath("notes-old");
        QDir notesParent(lib.dir.path());
        QVERIFY(notesParent.rename(QStringLiteral("notes"), QStringLiteral("notes-old")));
        QVERIFY(QDir().mkpath(root));
        QVERIFY(!facade.getStatus().accessEnabled);
        QVERIFY(!permit->load());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);

        const QString store = lib.state + QStringLiteral("/mcp-write-grant.json");
        QVERIFY(QFile::setPermissions(store, QFileDevice::ReadOwner | QFileDevice::WriteOwner
            | QFileDevice::ReadGroup | QFileDevice::ReadOther));
        AppController restored(options);
        QVERIFY(!restored.writeFacade().getStatus().accessEnabled);
    }

    void failedReadServiceStartupRevokesPersistedWriteGrant() {
        Lib lib;
        const QString endpoint = lib.dir.filePath("runtime/read.sock");
        QVERIFY(makePrivateParent(endpoint));
        {
            AppController controller(lib.opts());
            QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
            QCOMPARE(controller.setWriteAccessEnabled(true), ReadError::None);
        }
        hn::platform::ReadService occupied;
        QVERIFY(occupied.listen(endpoint,
            [](const QJsonObject &) { return successBody(); },
            [] { return std::optional<quint64>(1); }));
        auto options = lib.opts();
        options.readServiceEndpoint = endpoint;
        AppController failed(options);
        QVERIFY(!failed.readAccessStatus().accessEnabled);
        QVERIFY(!failed.writeAccessStatus().accessEnabled);
        occupied.stop();
        AppController restarted(lib.opts());
        QVERIFY(!restarted.writeAccessStatus().accessEnabled);
    }

    void successfulReadReenableRotatesWritePermitAndEpoch() {
        Lib lib;
        AppController controller(lib.opts());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        WriteFacade &facade = controller.writeFacade();
        QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);
        const QString oldEpoch = facade.getStatus().epoch;
        auto oldPermit = facade.commitPermit();
        QVERIFY(oldPermit && oldPermit->load());
        QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
        QVERIFY(!oldPermit->load());
        const auto status = facade.getStatus();
        QVERIFY(status.accessEnabled);
        QVERIFY(status.epoch != oldEpoch);
    }

    void controllerTeardownRetiresPermitAndRestartUsesFreshEpoch() {
        Lib lib;
        auto options = lib.opts();
        auto permit = std::shared_ptr<std::atomic_bool>{};
        QString oldEpoch;
        {
            AppController controller(options);
            QCOMPARE(controller.setReadAccessEnabled(true), ReadError::None);
            WriteFacade &facade = controller.writeFacade();
            QCOMPARE(facade.setWriteAccessEnabled(true), ReadError::None);
            oldEpoch = facade.getStatus().epoch;
            permit = facade.commitPermit();
            QVERIFY(permit && permit->load());
        }
        QVERIFY(!permit->load());
        AppController restarted(options);
        const auto status = restarted.writeFacade().getStatus();
        QVERIFY(status.accessEnabled);
        QVERIFY(status.epoch != oldEpoch);
    }

    void closedDiskSnapshotReturnsExactAndEmptyBytesWithoutResettingRepositoryBaseline() {
        Lib lib;
        const QByteArray initial("# Exact disk text\n\nbody\n");
        lib.write("nested/read.md", initial);
        lib.write("empty.md", QByteArray());
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);

        const auto baseline = controller.repo().read("nested/read.md");
        QVERIFY(baseline.ok);

        const auto exact = facade.readNote("nested/read.md");
        QVERIFY2(exact.ok, qPrintable(QString::number(int(exact.error))));
        QCOMPARE(exact.snapshot.source, ReadSnapshot::Source::Disk);
        QCOMPARE(exact.snapshot.relativePath, QStringLiteral("nested/read.md"));
        QCOMPARE(exact.snapshot.bytes, initial);
        QCOMPARE(exact.snapshot.token, facade.readNote("nested/read.md").snapshot.token);
        const auto empty = facade.readNote("empty.md");
        QVERIFY(empty.ok);
        QVERIFY(empty.snapshot.bytes.isEmpty());

        QSignalSpy conflicts(&controller.repo(), &hn::core::NoteRepository::conflict);
        lib.write("nested/read.md", "external\n");
        controller.repo().reconcileNow();
        const auto changedDisk = facade.readNote("nested/read.md");
        QVERIFY(changedDisk.ok);
        QCOMPARE(changedDisk.snapshot.bytes, QByteArray("external\n"));
        controller.repo().save("nested/read.md", "local\n", baseline.revision);
        QTRY_COMPARE(conflicts.size(), 1);
    }

    void openSessionSnapshotReturnsCurrentUnsavedBufferAndDirtyState() {
        Lib lib;
        lib.write("draft.md", "original\n");
        AppController controller(lib.opts());
        auto *session = controller.openSticky("draft.md");
        QVERIFY(session);
        session->setTiming({60000, 60000});
        QVERIFY(session->editor()->setMode(hn::editor::Mode::Source));
        session->editor()->sourceEdit()->setPlainText("# Unsaved source\n\nnew body\n");
        const QByteArray expected("# Unsaved source\n\nnew body\n");
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);

        const auto first = facade.readNote("draft.md");
        const auto again = facade.readNote("draft.md");
        QVERIFY(first.ok);
        QCOMPARE(first.snapshot.source, ReadSnapshot::Source::OpenSession);
        QCOMPARE(first.snapshot.state, ReadSnapshot::SaveState::Dirty);
        QCOMPARE(first.snapshot.bytes, expected);
        QCOMPARE(first.snapshot.token, again.snapshot.token);

        session->editor()->sourceEdit()->setPlainText("# Changed again\n");
        QVERIFY(first.snapshot.token != facade.readNote("draft.md").snapshot.token);
    }

    void visualModeOpenSessionSnapshotReturnsCurrentUnsavedMarkdown() {
        Lib lib;
        lib.write("visual.md", "original\n");
        AppController controller(lib.opts());
        auto *session = controller.openSticky("visual.md");
        QVERIFY(session);
        session->setTiming({60000, 60000});
        QCOMPARE(session->editor()->mode(), hn::editor::Mode::Visual);
        session->editor()->visualEdit()->setPlainText("Visual unsaved sentence.");
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        const auto result = facade.readNote("visual.md");
        QVERIFY(result.ok);
        QCOMPARE(result.snapshot.source, ReadSnapshot::Source::OpenSession);
        QCOMPARE(result.snapshot.bytes, QByteArray("Visual unsaved sentence.\n"));
    }

    void tokensBindSourceSaveStateAndObservedExternalBytes() {
        Lib lib;
        lib.write("state.md", "same bytes\n");
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        const auto disk = facade.readNote("state.md");
        auto *session = controller.openSticky("state.md");
        QVERIFY(session);
        session->setTiming({60000, 60000});
        const auto open = facade.readNote("state.md");
        QVERIFY(open.ok);
        QVERIFY(disk.snapshot.token != open.snapshot.token);

        QVERIFY(session->editor()->setMode(hn::editor::Mode::Source));
        session->editor()->sourceEdit()->setPlainText("changed text\n");
        session->editor()->sourceEdit()->setPlainText("same bytes\n");
        const auto dirty = facade.readNote("state.md");
        QVERIFY(dirty.ok);
        QCOMPARE(open.snapshot.bytes, dirty.snapshot.bytes);
        QCOMPARE(open.snapshot.state, ReadSnapshot::SaveState::Clean);
        QCOMPARE(dirty.snapshot.state, ReadSnapshot::SaveState::Dirty);
        QVERIFY(open.snapshot.token != dirty.snapshot.token);

        session->editor()->sourceEdit()->setPlainText("another draft\n");
        const auto beforeExternal = facade.readNote("state.md");
        lib.write("state.md", "external observed\n");
        controller.repo().reconcileNow();
        QTRY_VERIFY(session->state() == NoteSession::State::Conflict);
        const auto afterExternal = facade.readNote("state.md");
        QVERIFY(afterExternal.ok);
        QVERIFY(beforeExternal.snapshot.token != afterExternal.snapshot.token);
        QCOMPARE(afterExternal.snapshot.state, ReadSnapshot::SaveState::Conflict);
        lib.write("state.md", "second external observation\n");
        controller.repo().reconcileNow();
        QTRY_COMPARE(session->externalBytes(), QByteArray("second external observation\n"));
        const auto afterSecondExternal = facade.readNote("state.md");
        QCOMPARE(afterSecondExternal.snapshot.bytes, afterExternal.snapshot.bytes);
        QVERIFY(afterSecondExternal.snapshot.token != afterExternal.snapshot.token);

        QCOMPARE(facade.setReadAccessEnabled(false), ReadError::None);
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        const auto afterEpoch = facade.readNote("state.md");
        QCOMPARE(afterEpoch.snapshot.bytes, afterSecondExternal.snapshot.bytes);
        QVERIFY(afterEpoch.snapshot.token != afterSecondExternal.snapshot.token);
    }

    void configuredPathChangeInvalidatesGrantEvenWhenAliasTargetsSameRoot() {
        Lib lib;
        lib.write("note.md", "x\n");
        const QString alias = lib.dir.filePath("alias");
        QVERIFY(QFile::link(lib.notes, alias));
        auto options = lib.opts();
        options.notesDir = alias;
        AppController controller(options);
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QVERIFY(facade.getStatus().accessEnabled);

        auto changed = controller.settings();
        changed.notesFolder = lib.notes;
        controller.applySettings(changed, controller.prefs());
        QVERIFY(!facade.getStatus().accessEnabled);
        QCOMPARE(facade.readNote("note.md").error, ReadError::Disabled);
    }

    void pendingConfiguredRootChangeInvalidatesGrantWhileSessionKeepsOldRepository() {
        Lib lib;
        lib.write("note.md", "x\n");
        QTemporaryDir other;
        QVERIFY(QDir().mkpath(other.filePath("notes")));
        AppController controller(lib.opts());
        QVERIFY(controller.openSticky("note.md"));
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QVERIFY(facade.getStatus().accessEnabled);

        auto changed = controller.settings();
        changed.notesFolder = other.filePath("notes");
        controller.applySettings(changed, controller.prefs());
        QCOMPARE(controller.notesRoot(), lib.notes); // open sessions defer swapping repositories
        QVERIFY(!facade.getStatus().accessEnabled);
        QCOMPARE(facade.readNote("note.md").error, ReadError::Disabled);
    }

    void replacingLibraryRootAtSameConfiguredPathInvalidatesGrant() {
        Lib lib;
        lib.write("note.md", "original root\n");
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QVERIFY(facade.readNote("note.md").ok);

        const QString moved = lib.dir.filePath("old-notes");
        QVERIFY(QDir().rename(lib.notes, moved));
        QVERIFY(QDir().mkpath(lib.notes));
        QFile replacement(lib.dir.filePath("notes/note.md"));
        QVERIFY(replacement.open(QIODevice::WriteOnly));
        QCOMPARE(replacement.write("replacement root\n"), qint64(17));
        replacement.close();

        QVERIFY(!facade.getStatus().accessEnabled);
        QCOMPARE(facade.readNote("note.md").error, ReadError::Disabled);
    }

    void statusDoesNotReportNotStartedAfterLazyIndexWasCreated() {
        Lib lib;
        lib.write("note.md", "body\n");
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(facade.getStatus().indexState, QStringLiteral("not_started"));
        QVERIFY(!controller.hasIndex());

        controller.index();
        QVERIFY(controller.hasIndex());
        const auto status = facade.getStatus();
        QCOMPARE(status.indexState, QStringLiteral("syncing"));
        QTRY_COMPARE_WITH_TIMEOUT(facade.getStatus().indexState, QStringLiteral("ready"), 5000);
        QVERIFY(facade.getStatus().indexDetail.isEmpty());
        QVERIFY(!facade.getStatus().libraryId.isEmpty());
        QCOMPARE(facade.getStatus().libraryName, QFileInfo(lib.notes).fileName());
    }

    void metadataValidationRejectsUnsafePathsWithoutReadingContents() {
        Lib lib;
        lib.write("note.md", "body\n");
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.validateNotePath("note.md"), ReadError::Disabled);
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(facade.validateNotePath("note.md"), ReadError::None);
        QCOMPARE(facade.validateNotePath("../note.md"), ReadError::InvalidPath);
        QCOMPARE(facade.validateNotePath("missing.md"), ReadError::Missing);
        const QString outside = lib.dir.filePath("outside.md");
        QFile file(outside); QVERIFY(file.open(QIODevice::WriteOnly)); file.write("private"); file.close();
        QVERIFY(QFile::link(outside,lib.notes+"/alias.md"));
        QCOMPARE(facade.validateNotePath("alias.md"), ReadError::InvalidPath);
    }

    void badPathsAndNonMarkdownInputsAreRejected() {
        Lib lib;
        lib.write("note.txt", "plain\n");
        lib.write("folder/item.md", "child\n");
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        for (const QString &path : {QStringLiteral("../outside.md"), QStringLiteral("/tmp/outside.md"),
                                    QStringLiteral("folder/../../outside.md"), QStringLiteral("folder\\item.md"),
                                    QString::fromUtf8("bad\0name.md", 11)})
            QCOMPARE(facade.readNote(path).error, ReadError::InvalidPath);
        QCOMPARE(facade.readNote("missing.md").error, ReadError::Missing);
        QCOMPARE(facade.readNote("note.txt").error, ReadError::NotMarkdown);
        QCOMPARE(facade.readNote("folder").error, ReadError::NotMarkdown);
    }

    void symlinkEscapeIsRejectedAndUnreadableFilesAreNotEmptySuccess() {
        Lib lib;
        QTemporaryDir outside;
        QFile f(outside.filePath("secret.md"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write("secret\n"), qint64(7));
        f.close();
        QVERIFY(QFile::link(outside.path(), lib.dir.filePath("notes/escape")));
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(facade.readNote("escape/secret.md").error, ReadError::InvalidPath);

        lib.write("private.md", "private\n");
        const QString privatePath = lib.dir.filePath("notes/private.md");
        PermissionRestore restore(privatePath);
        QVERIFY(QFile::setPermissions(privatePath, QFileDevice::Permissions{}));
        QCOMPARE(facade.readNote("private.md").error, ReadError::Unreadable);
    }

    void openSessionCannotBypassSymlinkContainment() {
        Lib lib;
        QTemporaryDir outside;
        QFile external(outside.filePath("secret.md"));
        QVERIFY(external.open(QIODevice::WriteOnly));
        QCOMPARE(external.write("outside secret\n"), qint64(15));
        external.close();
        QVERIFY(QFile::link(outside.path(), lib.dir.filePath("notes/escape")));

        AppController controller(lib.opts());
        auto *session = controller.openSticky("escape/secret.md");
        QVERIFY(session); // the existing repository follows this symlink when opening a note
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(facade.readNote("escape/secret.md").error, ReadError::InvalidPath);

        const QString finalLink = lib.dir.filePath("notes/final-link.md");
        QVERIFY(QFile::link(outside.filePath("secret.md"), finalLink));
        auto *finalSession = controller.openSticky("final-link.md");
        QVERIFY(finalSession);
        QCOMPARE(facade.readNote("final-link.md").error, ReadError::InvalidPath);
    }

    void removedOpenDraftReturnsMissingUntilSessionRetainsTrustedFileIdentity() {
        Lib lib;
        lib.write("draft.md", "original\n");
        AppController controller(lib.opts());
        auto *session = controller.openSticky("draft.md");
        QVERIFY(session);
        session->setTiming({60000, 60000});
        QVERIFY(session->editor()->setMode(hn::editor::Mode::Source));
        session->editor()->sourceEdit()->setPlainText("unsaved draft\n");
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QVERIFY(QFile::remove(lib.dir.filePath("notes/draft.md")));
        controller.repo().reconcileNow();
        QTRY_COMPARE(session->state(), NoteSession::State::Removed);
        QCOMPARE(facade.readNote("draft.md").error, ReadError::Missing);
    }

    void oversizedContentIsRejectedBeforeReturningBytes() {
        Lib lib;
        lib.write("large.md", QByteArray(1024 * 1024 + 1, 'x'));
        AppController controller(lib.opts());
        ReadFacade facade(controller, grantPath(lib));
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QCOMPARE(facade.readNote("large.md").error, ReadError::TooLarge);
    }

    void grantStoreFailureFailsClosedAndMalformedGrantDoesNotEnableAccess() {
        Lib lib;
        lib.write("note.md", "private\n");
        const QString store = grantPath(lib);
        QVERIFY(QDir().mkpath(QFileInfo(store).absolutePath()));
        QVERIFY(QDir().mkpath(store)); // a directory cannot be safely replaced by the grant store
        {
            AppController controller(lib.opts());
            ReadFacade facade(controller, store);
            QCOMPARE(facade.setReadAccessEnabled(true), ReadError::PersistenceFailure);
            QVERIFY(!facade.getStatus().accessEnabled);
        }
        QVERIFY(QDir(store).removeRecursively());
        {
            AppController controller(lib.opts());
            ReadFacade facade(controller, store);
            QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        }
        {
            PermissionRestore restore(store);
            QVERIFY(QFile::setPermissions(store, QFileDevice::Permissions{}));
            AppController controller(lib.opts());
            ReadFacade facade(controller, store);
            QVERIFY(!facade.getStatus().accessEnabled);
        }
        QVERIFY(QFile::remove(store));
        QFile malformed(store);
        QVERIFY(malformed.open(QIODevice::WriteOnly));
        QCOMPARE(malformed.write("not-json"), qint64(8));
        malformed.close();
        {
            AppController controller(lib.opts());
            ReadFacade facade(controller, store);
            QVERIFY(!facade.getStatus().accessEnabled);
            QVERIFY(!facade.readNote("note.md").ok);
        }
    }

    void revokeDisablesImmediatelyWhenPersistentUpdateFails() {
        Lib lib;
        lib.write("note.md", "private\n");
        const QString store = grantPath(lib);
        AppController controller(lib.opts());
        ReadFacade facade(controller, store);
        QCOMPARE(facade.setReadAccessEnabled(true), ReadError::None);
        QVERIFY(facade.getStatus().accessEnabled);
        QVERIFY(QFile::remove(store));
        QVERIFY(QDir().mkpath(store));
        QCOMPARE(facade.setReadAccessEnabled(false), ReadError::PersistenceFailure);
        QVERIFY(!facade.getStatus().accessEnabled);
        QCOMPARE(facade.readNote("note.md").error, ReadError::Disabled);
    }
};

QTEST_MAIN(AppReadFacadeTest)
#include "app_read_facade_test.moc"
