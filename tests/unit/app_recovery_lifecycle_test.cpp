#include "app_test_util.h"
#include "hn/core/recovery_store.h"
#include <QScopeGuard>

using namespace apptest;
using St = NoteSession::State;

class RecoveryLifecycleTest : public QObject {
    Q_OBJECT
private slots:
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
