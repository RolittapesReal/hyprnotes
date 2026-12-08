#include "app_test_util.h"
#include "hn/core/worker.h"
#include <future>
#include <QMenu>
#include <QTimer>
#include <unistd.h>

using namespace apptest;

class StickyCloseReturnTest : public QObject {
    Q_OBJECT
private slots:
    void closeButtonReturnsSameEditorToVisibleOrganizer() {
        Lib l; l.write("a.md", "# A\n\nbase\n");
        AppController c(l.opts());
        auto *s = c.openInOrganizer("a.md");
        QVERIFY(s);
        c.showOrganizer();
        QTRY_VERIFY(c.organizer()->isVisible());
        auto *editor = s->editor();
        QVERIFY(c.popOut("a.md"));
        QVERIFY(c.organizer()->isVisible());
        QTRY_VERIFY([&] {
            auto *model = c.organizer()->list()->model();
            for (int row = 0; row < model->rowCount(); ++row)
                if (model->index(row, 0).data(NoteListModel::RelRole).toString() == "a.md") return true;
            return false;
        }());
        bool found = false;
        bool open = false;
        for (int row = 0; row < c.organizer()->list()->model()->rowCount(); ++row) {
            const QModelIndex index = c.organizer()->list()->model()->index(row, 0);
            if (index.data(NoteListModel::RelRole).toString() == "a.md") {
                found = true;
                open = index.data(NoteListModel::OpenRole).toBool();
            }
        }
        QVERIFY(found);
        QVERIFY(open);

        c.stickyOf("a.md")->closeButton()->click();
        QTRY_VERIFY(!c.stickyOf("a.md"));
        QCOMPARE(c.session("a.md"), s);
        QCOMPARE(c.organizer()->currentSession(), s);
        QCOMPARE(s->editor(), editor);
        found = false;
        open = false;
        for (int row = 0; row < c.organizer()->list()->model()->rowCount(); ++row) {
            const QModelIndex index = c.organizer()->list()->model()->index(row, 0);
            if (index.data(NoteListModel::RelRole).toString() == "a.md") {
                found = true;
                open = index.data(NoteListModel::OpenRole).toBool();
            }
        }
        QVERIFY(found);
        QVERIFY(!open);
        QVERIFY(sessionsMatchWindows(c));
        c.closeNote("a.md");
        QTRY_VERIFY(!c.session("a.md"));
    }

    void stickyContextMenuCloseReturnsSameEditor() {
        Lib l; l.write("a.md", "# A\n");
        AppController c(l.opts());
        auto *s = c.openInOrganizer("a.md");
        c.showOrganizer();
        QTRY_VERIFY(c.organizer()->isVisible());
        QVERIFY(c.popOut("a.md"));
        auto *w = c.stickyOf("a.md");
        QTimer::singleShot(0, [] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu) return;
            for (QAction *action : menu->actions()) {
                if (action->text() == QObject::tr("Close note")) {
                    menu->setActiveAction(action);
                    QTest::keyClick(menu, Qt::Key_Return);
                    return;
                }
            }
        });
        c.showNoteContextMenu("a.md", QPoint(1, 1), w, true);
        QTRY_VERIFY(!c.stickyOf("a.md"));
        QCOMPARE(c.organizer()->currentSession(), s);
        QVERIFY(sessionsMatchWindows(c));
        c.closeNote("a.md");
        QTRY_VERIFY(c.openNotes().isEmpty());
    }

    void visibleOrganizerReceivesStickyEvenWhenShowingAnotherNote() {
        Lib l; l.write("a.md", "# A\n"); l.write("b.md", "# B\n");
        AppController c(l.opts());
        auto *a = c.openInOrganizer("a.md");
        c.showOrganizer();
        QTRY_VERIFY(c.organizer()->isVisible());
        QVERIFY(c.popOut("a.md"));
        auto *b = c.openInOrganizer("b.md");
        QVERIFY(b);
        QVERIFY(c.organizer()->isVisible());
        auto *editor = a->editor();
        c.stickyOf("a.md")->close();
        QTRY_VERIFY(!c.stickyOf("a.md"));
        QCOMPARE(c.organizer()->currentSession(), a);
        QCOMPARE(a->editor(), editor);
        QVERIFY(sessionsMatchWindows(c));
        c.closeNote("a.md");
        c.closeNote("b.md");
        QTRY_VERIFY(c.openNotes().isEmpty());
    }

    void hiddenOrMissingOrganizerDoesNotOpenOnStickyClose() {
        for (bool createOrganizer : {false, true}) {
            Lib l; l.write("a.md", "# A\n");
            AppController c(l.opts());
            auto *s = c.openSticky("a.md");
            if (createOrganizer) { c.showOrganizer(); c.organizer()->hide(); }
            QVERIFY(!c.organizer() || !c.organizer()->isVisible());
            c.stickyOf("a.md")->close();
            QTRY_VERIFY(!c.session("a.md"));
            QVERIFY(!c.organizer() || !c.organizer()->isVisible());
            Q_UNUSED(s);
        }
    }

    void hiddenOrganizerKeepsItsCurrentEditorAndStaysHidden() {
        Lib l; l.write("a.md", "# A\n"); l.write("b.md", "# B\n");
        AppController c(l.opts());
        auto *b = c.openInOrganizer("b.md");
        auto *organizer = c.organizer();
        QVERIFY(organizer);
        QVERIFY(!organizer->isVisible());
        auto *a = c.openSticky("a.md");
        c.stickyOf("a.md")->close();
        QTRY_VERIFY(!c.session("a.md"));
        QCOMPARE(c.organizer()->currentSession(), b);
        QVERIFY(!organizer->isVisible());
        QCOMPARE(b->editor(), organizer->currentSession()->editor());
        c.closeNote("b.md");
        QTRY_VERIFY(c.openNotes().isEmpty());
        Q_UNUSED(a);
    }

    void failedSaveWhileOrganizerHiddenKeepsStickyOpen() {
        if (geteuid() == 0) QSKIP("root ignores directory permissions");
        Lib l; l.write("a.md", "# A\n\nbase\n");
        AppController c(l.opts());
        auto *s = c.openSticky("a.md");
        s->setTiming({100, 300});
        QVERIFY(QFile::setPermissions(l.notes, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        typeText(s, "draft");
        QTRY_COMPARE_WITH_TIMEOUT(s->state(), NoteSession::State::Failed, 4000);
        auto *w = c.stickyOf("a.md");
        QVERIFY(w);
        QSignalSpy closeRefused(s, &NoteSession::closeRefused);
        w->close();
        QTRY_COMPARE(closeRefused.count(), 1);
        QCOMPARE(s->state(), NoteSession::State::Failed);
        QVERIFY(c.session("a.md") == s);
        QVERIFY(c.stickyOf("a.md") == w);
        QVERIFY(w->isVisible());
        QVERIFY(s->editor()->toMarkdownBytes().contains("draft"));
        QVERIFY(QFile::setPermissions(l.notes, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        w->status()->button("retry")->click();
        QTRY_COMPARE_WITH_TIMEOUT(s->state(), NoteSession::State::Clean, 4000);
        QVERIFY(c.session("a.md") == s);
        c.closeNote("a.md");
        QTRY_VERIFY(!c.session("a.md"));
    }

    void closeAfterHiddenCloseStartedCancelsStaleReleaseAndKeepsDraft() {
        Lib l; l.write("a.md", "# A\n\nbase\n");
        AppController c(l.opts());
        c.showOrganizer();
        c.organizer()->hide(); // instantiate/sync Organizer before gating the save worker
        auto *s = c.openSticky("a.md");
        s->setTiming({60000, 60000});
        typeText(s, "draft");
        const QByteArray draft = s->editor()->toMarkdownBytes();
        const int cursor = s->cursorPosition();
        struct SaveGate {
            std::promise<void> entered;
            std::future<void> reached = entered.get_future();
            std::promise<void> release;
            std::shared_future<void> waiting = release.get_future().share();
            bool released = false;
            ~SaveGate() { open(); hn::core::Worker::shared().clearBeforeDequeueHookForTest(); }
            void open() { if (!released) { released = true; release.set_value(); } }
        } gate;
        hn::core::Worker::shared().setBeforeDequeueHookForTest(hn::core::Worker::Save, {}, [&gate] {
            gate.entered.set_value();
            gate.waiting.wait();
        });
        c.closeNote("a.md"); // hold the save while a close continuation is pending
        QVERIFY(gate.reached.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
        QVERIFY(c.session("a.md"));
        c.organizer()->show(); // avoid processing queued index work while the save worker is gated
        c.stickyOf("a.md")->close();
        QVERIFY(!c.stickyOf("a.md"));
        QVERIFY(c.session("a.md"));
        QCOMPARE(c.organizer()->currentSession(), s);
        QCOMPARE(c.session("a.md")->editor(), s->editor());
        QCOMPARE(s->editor()->toMarkdownBytes(), draft);
        QCOMPARE(s->cursorPosition(), cursor);
        QVERIFY(s->editor()->canUndo());
        QVERIFY(sessionsMatchWindows(c));
        gate.open();
        QTRY_COMPARE(s->state(), NoteSession::State::Clean);
        QVERIFY(c.session("a.md"));
        QCOMPARE(s->editor()->toMarkdownBytes(), draft);
        QVERIFY(s->editor()->undo());
        QCOMPARE(s->editor()->toMarkdownBytes(), QByteArray("# A\n\nbase\n"));
        QVERIFY(s->editor()->redo());
        QCOMPARE(s->editor()->toMarkdownBytes(), draft);
        c.closeNote("a.md");
        QTRY_VERIFY(!c.session("a.md"));
    }
};

QTEST_MAIN(StickyCloseReturnTest)
#include "app_sticky_close_return_test.moc"
