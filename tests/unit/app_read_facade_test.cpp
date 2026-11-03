#include "app_test_util.h"
#include "read_facade.h"
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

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
