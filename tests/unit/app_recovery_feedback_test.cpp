#include "app_test_util.h"
#include "note_session.h"
#include "hn/core/recovery_store.h"
#include <QCoreApplication>
#include <QFontMetrics>
#include <QLabel>
#include <QPushButton>

using namespace apptest;
using hn::platform::Action;

static bool prepareMissingExternalRecovery(Lib &lib, const QString &rel) {
    lib.write(rel, "base\n");
    {
        hn::core::NoteRepository repo(lib.notes, lib.state + "/recovery");
        const auto snapshot = repo.read(rel);
        if (!snapshot.ok) return false;
        lib.write(rel, "external version\n");
        QSignalSpy conflict(&repo, &hn::core::NoteRepository::conflict);
        repo.save(rel, "local draft\n", snapshot.revision);
        if (!conflict.wait(5000) || conflict.size() != 1) return false;
    }
    const QString unresolved = lib.state + "/recovery/unresolved";
    const QStringList entries = QDir(unresolved).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    return entries.size() == 1 && QFile::remove(unresolved + "/" + entries.first() + "/external");
}

class RecoveryFeedbackTest : public QObject {
    Q_OBJECT
private slots:
    void restoreFailureBannerPersistsUntilDismissed_data() {
        QTest::addColumn<int>("fontSize");
        QTest::newRow("normal") << 14;
        QTest::newRow("large") << 32;
    }
    void restoreFailureBannerPersistsUntilDismissed() {
        QFETCH(int, fontSize);
        Lib lib;
        const QString rel = QStringLiteral("projects/recovery/conflict.md");
        lib.write("unrelated.md", "leave this alone\n");
        lib.write("second-unrelated.md", "a separate fixture note\n");
        QVERIFY(prepareMissingExternalRecovery(lib, rel));
        const QByteArray externalOnDisk = "external version\n";
        const QByteArray retainedLocalDraft = "local draft\n";
        QCOMPARE(lib.read(rel), externalOnDisk);
        QCOMPARE(lib.read("unrelated.md"), QByteArray("leave this alone\n"));
        QCOMPARE(lib.read("second-unrelated.md"), QByteArray("a separate fixture note\n"));

        auto options = lib.opts();
        options.recoveryPrompt = [](const QList<hn::core::RecoveryEntry> &) {
            return RecoveryChoice::Restore;
        };

        AppController controller(options);
        auto settings = controller.settings();
        settings.fontSize = fontSize;
        controller.applySettings(settings, controller.prefs());
        QSignalSpy errors(&controller, &AppController::errorOccurred);
        QVERIFY(controller.handleAction(Action::ShowOrganizer));
        QCOMPARE(errors.size(), 1);
        const auto afterFailedRestore = controller.repo().recoverableDrafts();
        QCOMPARE(afterFailedRestore.size(), 1);
        QCOMPARE(afterFailedRestore.first().relPath, rel);
        QVERIFY(!afterFailedRestore.first().externalAvailable);
        QCOMPARE(afterFailedRestore.first().local, retainedLocalDraft);
        QCOMPARE(lib.read(rel), externalOnDisk);
        QCOMPARE(lib.read("unrelated.md"), QByteArray("leave this alone\n"));
        QCOMPARE(lib.read("second-unrelated.md"), QByteArray("a separate fixture note\n"));
        QVERIFY(controller.organizer());
        QTRY_VERIFY(controller.organizer()->isVisible());
        controller.organizer()->resize(720, 480);
        QCoreApplication::processEvents();
        QCOMPARE(controller.organizer()->size(), QSize(720, 480));
        QVERIFY(!controller.organizer()->currentSession());

        auto *notice = controller.organizer()->findChild<QLabel *>("hnRecoveryNotice");
        QVERIFY(notice);
        QVERIFY(notice->isVisibleTo(controller.organizer()));
        QVERIFY(!controller.organizer()->editorPane()->isAncestorOf(notice));
        QVERIFY(notice->wordWrap());
        QCOMPARE(notice->textFormat(), Qt::PlainText);
        QVERIFY(notice->text().contains(rel));
        QVERIFY(notice->text().contains("draft"));
        QVERIFY(notice->text().contains("recovery"));
        QVERIFY(notice->accessibleName().contains(rel));

        QVERIFY(controller.openInOrganizer("second-unrelated.md"));
        QVERIFY(controller.organizer()->currentSession());
        QCOMPARE(controller.organizer()->currentSession()->rel(), QString("second-unrelated.md"));
        QVERIFY(notice->isVisibleTo(controller.organizer()));

        auto *dismiss = controller.organizer()->findChild<QPushButton *>("hnDismissRecoveryNotice");
        QVERIFY(dismiss);
        const auto insideOrganizer = [organizer = controller.organizer()](QWidget *widget) {
            return QRect(widget->mapTo(organizer, QPoint()), widget->size());
        };
        QVERIFY(controller.organizer()->rect().contains(insideOrganizer(notice)));
        QVERIFY(controller.organizer()->rect().contains(insideOrganizer(dismiss)));
        const int textHeight = QFontMetrics(notice->font()).boundingRect(
            QRect(0, 0, notice->contentsRect().width(), 10000), Qt::TextWordWrap, notice->text()).height();
        const int labelHeight = notice->heightForWidth(notice->contentsRect().width());
        QVERIFY2(notice->height() >= qMax(textHeight, labelHeight),
                 qPrintable(QString("notice text needs %1px (metrics) / %2px (label) but has %3px at font %4")
                                .arg(textHeight).arg(labelHeight).arg(notice->height()).arg(fontSize)));
        const QString screenshotDir = qEnvironmentVariable("HN_SCREENSHOT_DIR");
        if (!screenshotDir.isEmpty())
            QVERIFY(controller.organizer()->grab().save(screenshotDir + QString("/recovery-notice-%1.png").arg(fontSize)));
        dismiss->click();
        QVERIFY(!notice->isVisibleTo(controller.organizer()));
        QVERIFY(controller.openInOrganizer("unrelated.md"));
        controller.organizer()->hide();
        controller.showOrganizer();
        QCoreApplication::processEvents();
        QVERIFY(!notice->isVisibleTo(controller.organizer()));
    }

    void newNoteShowsFailureOnStickyAndKeepsOrganizerNoticePending() {
        Lib lib;
        const QString rel = QStringLiteral("projects/recovery/conflict.md");
        QVERIFY(prepareMissingExternalRecovery(lib, rel));

        auto options = lib.opts();
        options.recoveryPrompt = [](const QList<hn::core::RecoveryEntry> &) {
            return RecoveryChoice::Restore;
        };
        AppController controller(options);
        QVERIFY(controller.handleAction(Action::NewNote));
        QVERIFY(!controller.organizer());
        QCOMPARE(controller.stickies().size(), 1);
        auto *status = controller.stickies().first()->status();
        QTRY_VERIFY(status->isVisible());
        QVERIFY(status->detailText().contains(rel));
        QVERIFY(status->detailText().contains("recovery"));

        controller.showOrganizer();
        auto *notice = controller.organizer()->findChild<QLabel *>("hnRecoveryNotice");
        QVERIFY(notice);
        QVERIFY(notice->isVisibleTo(controller.organizer()));
        QVERIFY(notice->text().contains(rel));
        QVERIFY(notice->text().contains("draft"));
        QVERIFY(notice->text().contains("recovery"));
    }

    void missingOriginalRestoreFailureKeepsDraftAndExplainsRecovery() {
        Lib lib;
        const QString rel = QStringLiteral("blocked/note.md");
        const QByteArray blocker = "leave this file untouched\n";
        const QByteArray localDraft = "recovered local draft\n";
        lib.write("blocked", blocker);
        hn::core::RecoveryStore recovery(lib.state + "/recovery");
        QString recoveryError;
        QVERIFY(recovery.writePending(QDir::cleanPath(lib.notes), rel, localDraft, nullptr, 0, &recoveryError));

        auto options = lib.opts();
        options.recoveryPrompt = [](const QList<hn::core::RecoveryEntry> &) {
            return RecoveryChoice::Restore;
        };
        AppController controller(options);
        QSignalSpy errors(&controller, &AppController::errorOccurred);
        QVERIFY(controller.handleAction(Action::ShowOrganizer));

        QCOMPARE(errors.size(), 1);
        QVERIFY(errors.constFirst().constFirst().toString().contains(rel));
        QVERIFY(errors.constFirst().constFirst().toString().contains("recovery", Qt::CaseInsensitive));
        QCOMPARE(lib.read("blocked"), blocker);
        QCOMPARE(lib.read(rel), QByteArray("<missing>"));
        QVERIFY(!controller.session(rel));
        const auto drafts = controller.repo().recoverableDrafts();
        QCOMPARE(drafts.size(), 1);
        QCOMPARE(drafts.first().relPath, rel);
        QCOMPARE(drafts.first().local, localDraft);

        auto *notice = controller.organizer()->findChild<QLabel *>("hnRecoveryNotice");
        QVERIFY(notice);
        QVERIFY(notice->isVisibleTo(controller.organizer()));
        QVERIFY(notice->text().contains(rel));
        QVERIFY(notice->text().contains("recovery", Qt::CaseInsensitive));
    }
};

QTEST_MAIN(RecoveryFeedbackTest)
#include "app_recovery_feedback_test.moc"
