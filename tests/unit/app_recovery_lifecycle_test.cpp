#include "app_test_util.h"
#include "hn/core/recovery_store.h"
#include <QScopeGuard>
#include <unistd.h>

using namespace apptest;
using St = NoteSession::State;

class RecoveryLifecycleTest : public QObject {
    Q_OBJECT
private slots:
    void secureSaveAdmissionKeepsSessionSaveHookAndUndoableEditorFlow() {
        Lib l;
        l.write("guarded.md", "base\n");
        AppController controller(l.opts());
        NoteSession *session = controller.openSticky("guarded.md");
        QVERIFY(session);
        hn::core::ConditionalSnapshot disk;
        QVERIFY(controller.repo().readConditionalSnapshot("guarded.md", &disk));
        QString error;
        QVERIFY2(session->enableSecureSaves(disk, &error), qPrintable(error));

        bool hookCalled = false;
        session->setPreSaveHook([&](const QByteArray &bytes) {
            hookCalled = true;
            return bytes + "hook\n";
        });
        typeText(session, "EDIT");
        QVERIFY(session->dirty());
        session->flush();
        QTRY_COMPARE_WITH_TIMEOUT(session->state(), St::Clean, 5000);
        QVERIFY(hookCalled);
        QVERIFY(l.read("guarded.md").contains("hook"));
        QVERIFY(session->editor()->undo());
        QString copyRel;
        QVERIFY(session->saveLocalCopy(&copyRel));
        QVERIFY(copyRel.endsWith(QStringLiteral(" (local copy).md")));
        QVERIFY(l.read(copyRel) != QByteArray("<missing>"));
    }

    void failedSecureReadmissionCannotDowngradeLocalCopyGuard() {
        Lib l;
        l.write("folder/n.md", "base\n");
        AppController controller(l.opts());
        NoteSession *session = controller.openSticky("folder/n.md");
        QVERIFY(session);
        hn::core::ConditionalSnapshot disk;
        QVERIFY(controller.repo().readConditionalSnapshot("folder/n.md", &disk));
        QVERIFY(session->enableSecureSaves(disk));
        hn::core::ConditionalSnapshot wrong = disk;
        wrong.fileId.append("changed");
        QVERIFY(!session->enableSecureSaves(wrong));

        typeText(session, "ASSISTED");
        const QString outside = l.dir.filePath("outside");
        QVERIFY(QDir().mkpath(outside));
        QFile sentinel(outside + "/n (local copy).md");
        QVERIFY(sentinel.open(QIODevice::WriteOnly));
        sentinel.write("outside sentinel");
        sentinel.close();
        QVERIFY(QDir().rename(l.notes + "/folder", l.notes + "/folder.saved"));
        QVERIFY(::symlink(QFile::encodeName(outside).constData(), QFile::encodeName(l.notes + "/folder").constData()) == 0);
        const QStringList beforeEntries = QDir(outside).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name);

        QString copy;
        QVERIFY(!session->saveLocalCopy(&copy));
        QFile external(outside + "/n (local copy).md");
        QVERIFY(external.open(QIODevice::ReadOnly));
        QCOMPARE(external.readAll(), QByteArray("outside sentinel"));
        QCOMPARE(QDir(outside).entryList(QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDir::Name), beforeEntries);
        QVERIFY(session->dirty());
    }

    void failedSessionSaveSurvivesControllerRestartAndReopens() {
        Lib l;
        const QByteArray originalDisk = "# Draft\n\noriginal body\n";
        const QByteArray unrelated = "# Other\n\nleave unchanged\n";
        l.write("draft.md", originalDisk);
        l.write("unrelated.md", unrelated);

        QByteArray failedDraft;
        {
            const QString folder = l.notes;
            const QFileDevice::Permissions originalPermissions = QFile::permissions(folder);
            const auto restorePermissions = qScopeGuard([folder, originalPermissions] {
                QFile::setPermissions(folder, originalPermissions);
            });

            AppController controller(l.opts());
            NoteSession *session = controller.openSticky("draft.md");
            QVERIFY(session);
            QCOMPARE(l.read("draft.md"), originalDisk);
            QCOMPARE(l.read("unrelated.md"), unrelated);

            QVERIFY(QFile::setPermissions(folder, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
            typeText(session, "LOCAL-DRAFT");
            failedDraft = session->editor()->toMarkdownBytes();
            QVERIFY(failedDraft.contains("LOCAL-DRAFT"));
            session->flush();
            QTRY_COMPARE_WITH_TIMEOUT(session->state(), St::Failed, 5000);

            QCOMPARE(l.read("draft.md"), originalDisk);
            QCOMPARE(l.read("unrelated.md"), unrelated);
            hn::core::RecoveryStore recovery(l.state + "/recovery");
            const auto unresolved = recovery.unresolved(QDir::cleanPath(l.notes));
            QCOMPARE(unresolved.size(), 1);
            QCOMPARE(unresolved.first().relPath, QString("draft.md"));
            QCOMPARE(unresolved.first().local, failedDraft);
        } // Destroy the failed controller without retrying or flushing its session.

        // The restart sees the already persisted recovery payload while disk still has the original bytes.
        QCOMPARE(l.read("draft.md"), originalDisk);
        QCOMPARE(l.read("unrelated.md"), unrelated);
        {
            hn::core::RecoveryStore recovery(l.state + "/recovery");
            const auto unresolved = recovery.unresolved(QDir::cleanPath(l.notes));
            QCOMPARE(unresolved.size(), 1);
            QCOMPARE(unresolved.first().local, failedDraft);
        }

        auto options = l.opts();
        options.recoveryPrompt = [](const QList<hn::core::RecoveryEntry> &) { return RecoveryChoice::Restore; };
        AppController restarted(options);
        QVERIFY(restarted.handleAction(hn::platform::Action::ShowOrganizer));
        NoteSession *restored = restarted.session("draft.md");
        QVERIFY(restored);
        QCOMPARE(restored->state(), St::Dirty);
        QCOMPARE(restored->editor()->toMarkdownBytes(), failedDraft);

        QTRY_COMPARE_WITH_TIMEOUT(restored->state(), St::Clean, 5000);
        QCOMPARE(l.read("draft.md"), failedDraft);
        QCOMPARE(l.read("unrelated.md"), unrelated);
        QTRY_VERIFY_WITH_TIMEOUT(restarted.repo().recoverableDrafts().isEmpty(), 5000);

        restarted.closeNote("draft.md");
        QTRY_VERIFY_WITH_TIMEOUT(!restarted.session("draft.md"), 4000);
        NoteSession *reopened = restarted.openSticky("draft.md");
        QVERIFY(reopened);
        QCOMPARE(reopened->state(), St::Clean);
        QCOMPARE(reopened->editor()->toMarkdownBytes(), failedDraft);
        QVERIFY(reopened->editor()->visualEdit()->toPlainText().contains("LOCAL-DRAFT"));
        QCOMPARE(l.read("unrelated.md"), unrelated);
    }
};

QTEST_MAIN(RecoveryLifecycleTest)
#include "app_recovery_lifecycle_test.moc"
