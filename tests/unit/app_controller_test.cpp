#include "app_test_util.h"
#include "policy.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QPlainTextEdit>
#include <QMenu>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QWindow>

using namespace apptest;
using hn::platform::Action;

class ControllerTest : public QObject {
    Q_OBJECT
private slots:
    void initTestCase() {
        qInfo() << "Qt platform:" << QGuiApplication::platformName();
        QCOMPARE(QGuiApplication::platformName(), qEnvironmentVariable("QT_QPA_PLATFORM"));
    }
    void noteDetailsExposeFullIdentityWithoutEditing() {
        Lib lib;
        const QByteArray bytes("# A deliberately long note title with identifying words at the end\n\n#one #two #three #four #five #six #seven #eight\n");
        lib.write("nested/identity.md", bytes);
        AppController controller(lib.opts());
        auto *session = controller.openSticky("nested/identity.md");
        auto *window = controller.stickyOf("nested/identity.md");
        window->resize(260, 180);
        QTRY_VERIFY(window->isActiveWindow());
        QString disclosure; QStringList keyboardTrace; bool readOnly = false; bool keyboardRoute = false;
        QTimer::singleShot(0, &controller, [&] {
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if (!menu) return;
            const QStringList expected{QStringLiteral("Rename…\tF2"), QStringLiteral("Edit tags…"), QStringLiteral("Note details…")};
            keyboardRoute = true;
            for (const QString &item : expected) {
                QWindow *target = QGuiApplication::focusWindow();
                QWidget *focus = QApplication::focusWidget();
                keyboardTrace << QStringLiteral("before window=%1/%2 widget=%3/%4 popup=%5 active=%6").arg(
                    target ? QString::fromLatin1(target->metaObject()->className()) : QStringLiteral("<null>"),
                    target ? target->objectName() : QString(),
                    focus ? QString::fromLatin1(focus->metaObject()->className()) : QStringLiteral("<null>"),
                    focus ? focus->objectName() : QString(),
                    QApplication::activePopupWidget() ? QString::fromLatin1(QApplication::activePopupWidget()->metaObject()->className()) : QStringLiteral("<null>"),
                    menu->activeAction() ? menu->activeAction()->text() : QStringLiteral("<none>"));
                if (!target) { keyboardRoute = false; break; }
                QTest::keyClick(target, Qt::Key_Down);
                QCoreApplication::processEvents();
                keyboardTrace << QStringLiteral("after popup=%1 menuActive=%2 action=%3").arg(
                    QApplication::activePopupWidget() ? QString::fromLatin1(QApplication::activePopupWidget()->metaObject()->className()) : QStringLiteral("<null>"),
                    menu->isActiveWindow() ? QStringLiteral("true") : QStringLiteral("false"),
                    menu->activeAction() ? menu->activeAction()->text() : QStringLiteral("<none>"));
                if (QApplication::activePopupWidget() != menu || !menu->activeAction() || menu->activeAction()->text() != item) {
                    keyboardRoute = false;
                    break;
                }
            }
            if (!keyboardRoute) { menu->close(); return; }
            QTimer::singleShot(0, &controller, [&] {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog) return;
                if (auto *text = dialog->findChild<QPlainTextEdit *>()) {
                    readOnly = text->isReadOnly(); disclosure = text->toPlainText();
                    text->setFocus(Qt::TabFocusReason); QTest::keyClick(text, Qt::Key_End, Qt::ControlModifier);
                }
                dialog->reject();
            });
            QWindow *target = QGuiApplication::focusWindow();
            if (target) QTest::keyClick(target, Qt::Key_Return);
            else { keyboardRoute = false; menu->close(); }
        });
        QTest::keyClick(window, Qt::Key_F10, Qt::ShiftModifier);
        QCoreApplication::processEvents();
        QVERIFY2(keyboardRoute, qPrintable(keyboardTrace.join(QLatin1Char('\n'))));
        QVERIFY(readOnly);
        QVERIFY(disclosure.contains("identifying words at the end"));
        QVERIFY(disclosure.contains("nested/identity.md"));
        for (const auto *tag : {"one", "two", "three", "four", "five", "six", "seven", "eight"})
            QVERIFY2(disclosure.contains(QString("#") + tag), tag);
        QCOMPARE(session->editor()->toMarkdownBytes(), bytes);
        QVERIFY(!session->dirty());
    }
    void renameDialogExplainsFileAndPreservesHeading_data() {
        QTest::addColumn<bool>("accept");
        QTest::newRow("rename") << true;
        QTest::newRow("cancel") << false;
    }
    void renameExplanationFitsLargeText() {
        Lib lib; const QByteArray bytes("# A heading that stays\n\nBody.\n");
        lib.write("file.md", bytes);
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs());
        controller.openSticky("file.md");
        bool fits = false;
        QTimer::singleShot(0, &controller, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            QCoreApplication::processEvents();
            auto *input = dialog->findChild<QLineEdit *>();
            for (auto *label : dialog->findChildren<QLabel *>()) {
                if (!label->text().startsWith("This changes")) continue;
                fits = input && label->height() >= label->heightForWidth(label->width())
                    && !label->geometry().intersects(input->geometry())
                    && dialog->rect().contains(label->geometry());
            }
            if (const auto output = qEnvironmentVariable("HN_SCREENSHOT_DIR"); !output.isEmpty())
                dialog->grab().save(output + "/rename-32.png");
            dialog->reject();
        });
        controller.promptRename("file.md", controller.stickyOf("file.md"));
        QVERIFY2(fits, "The complete explanation must fit above the filename input at32px");
        QCOMPARE(lib.read("file.md"), bytes);
    }
    void compactWindowMenuTransfersNoteThroughKeyboard() {
        Lib lib; const QByteArray bytes("# Transfer test\n\nBody.\n"); lib.write("file.md", bytes);
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs()); controller.openSticky("file.md");
        auto *window = controller.stickyOf("file.md"); window->resize(260, 180);
        QTRY_VERIFY(window->isActiveWindow());
        auto *actions = window->header()->findChild<hn::app::ui::IconButton *>("hnStickyWindowActions");
        QVERIFY(actions && actions->isVisible()); actions->click();
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget()); QVERIFY(menu);
        QWindow *target = QGuiApplication::focusWindow(); QVERIFY(target);
        QTest::keyClick(target, Qt::Key_Down);
        QVERIFY(menu->activeAction()); QCOMPARE(menu->activeAction()->text(), QString("Move to Organizer"));
        target = QGuiApplication::focusWindow(); QVERIFY(target);
        QTest::keyClick(target, Qt::Key_Return);
        QVERIFY(!controller.stickyOf("file.md"));
        QVERIFY(controller.organizer());
        QCOMPARE(controller.organizer()->currentSession()->rel(), QString("file.md"));
        QCOMPARE(controller.organizer()->currentSession()->editor()->toMarkdownBytes(), bytes);
        QCOMPARE(lib.read("file.md"), bytes);
    }
    void transferFromStickyFocusesActiveEditor_data() {
        QTest::addColumn<int>("modeValue");
        QTest::newRow("visual") << int(hn::editor::Mode::Visual);
        QTest::newRow("source") << int(hn::editor::Mode::Source);
    }
    void transferFromStickyFocusesActiveEditor() {
        QFETCH(int, modeValue);
        Lib lib; lib.write("file.md", "# Transfer test\n\nBody.\n");
        AppController controller(lib.opts());
        auto settings = controller.settings(); settings.fontSize = 32;
        controller.applySettings(settings, controller.prefs());
        controller.showOrganizer(true);
        auto *organizer = controller.organizer(); QVERIFY(organizer);
        organizer->focusSearch();
        auto *session = controller.openSticky("file.md"); QVERIFY(session);
        auto *editor = session->editor(); QVERIFY(editor);
        QVERIFY(editor->setMode(static_cast<hn::editor::Mode>(modeValue)));
        typeText(session, "XYZ");
        QWidget *activeEdit = editor->activeEdit(); QVERIFY(activeEdit);
        if (auto *plain = qobject_cast<QPlainTextEdit *>(activeEdit)) {
            auto cursor = plain->textCursor(); cursor.setPosition(qMax(0, cursor.position() - 1)); plain->setTextCursor(cursor);
        } else if (auto *rich = qobject_cast<QTextEdit *>(activeEdit)) {
            auto cursor = rich->textCursor(); cursor.setPosition(qMax(0, cursor.position() - 1)); rich->setTextCursor(cursor);
        } else {
            QFAIL("Active editor control is not a text editor");
        }
        const int caret = session->cursorPosition();
        const QByteArray content = editor->toMarkdownBytes();
        QVERIFY(editor->canUndo());

        auto *window = controller.stickyOf("file.md"); QVERIFY(window);
        window->resize(260, 180);
        QTRY_VERIFY(window->isActiveWindow());
        auto *actions = window->header()->findChild<hn::app::ui::IconButton *>("hnStickyWindowActions");
        QVERIFY(actions && actions->isVisible());
        actions->click();
        auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget()); QVERIFY(menu);
        QWindow *target = QGuiApplication::focusWindow(); QVERIFY(target);
        QTest::keyClick(target, Qt::Key_Down);
        QVERIFY(menu->activeAction());
        QCOMPARE(menu->activeAction()->text(), QStringLiteral("Move to Organizer"));
        target = QGuiApplication::focusWindow(); QVERIFY(target);
        QTest::keyClick(target, Qt::Key_Return);

        QTRY_VERIFY(!controller.stickyOf("file.md"));
        QCOMPARE(controller.organizer()->currentSession(), session);
        QCOMPARE(controller.organizer()->currentSession()->editor(), editor);
        QCOMPARE(editor->activeEdit(), activeEdit);
        QTRY_COMPARE(QApplication::focusWidget(), activeEdit);
        QCOMPARE(session->cursorPosition(), caret);
        QCOMPARE(editor->toMarkdownBytes(), content);
        QVERIFY(editor->canUndo());
        QCOMPARE(session, controller.session("file.md"));
    }
    void renameDialogExplainsFileAndPreservesHeading() {
        QFETCH(bool, accept);
        Lib lib; const QByteArray bytes("# UI consistency audit\n\nBody text.\n");
        lib.write("00-UI Audit.md", bytes);
        AppController controller(lib.opts());
        auto *session = controller.openSticky("00-UI Audit.md");
        auto *window = controller.stickyOf("00-UI Audit.md");
        QString title, text, confirmation, initial;
        QTimer::singleShot(0, &controller, [&] {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog) return;
            title = dialog->windowTitle();
            for (auto *label : dialog->findChildren<QLabel *>()) text += label->text() + " ";
            if (auto *input = dialog->findChild<QLineEdit *>()) { initial = input->text(); input->setText("01-renamed"); }
            if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
                if (auto *button = buttons->button(QDialogButtonBox::Ok)) confirmation = button->text();
            if (accept) dialog->accept(); else dialog->reject();
        });
        controller.promptRename("00-UI Audit.md", window);
        QCOMPARE(title, QString("Rename file"));
        QCOMPARE(initial, QString("00-UI Audit"));
        QCOMPARE(confirmation, QString("Rename file"));
        QVERIFY(text.contains("heading", Qt::CaseInsensitive));
        QVERIFY(text.contains("filename", Qt::CaseInsensitive));
        const auto path = accept ? QString("01-renamed.md") : QString("00-UI Audit.md");
        QCOMPARE(lib.read(path), bytes);
        QCOMPARE(session->title(), QString("UI consistency audit"));
        QCOMPARE(session->rel(), path);
        QVERIFY(!QFile::exists(lib.notes + (accept ? "/00-UI Audit.md" : "/01-renamed.md")));
    }
    void tray_policy_logic() {
        QCOMPARE(organizerCloseAction(true, true), OrganizerClose::HideToTray);
        QCOMPARE(organizerCloseAction(true, false), OrganizerClose::CloseNormally);
        QCOMPARE(organizerCloseAction(false, true), OrganizerClose::CloseNormally);
        QVERIFY(exitAfterWindowClosed(false, 0));
        QVERIFY(!exitAfterWindowClosed(false, 1));   // hidden/other-workspace stickies still count
        QVERIFY(!exitAfterWindowClosed(true, 0));    // usable tray keeps the idle instance
    }

    void open_popout_popin_close_release() {
        Lib l; l.write("a.md", "# A\n\nalpha\n"); l.write("b.md", "# B\n\nbeta\n");
        AppController c(l.opts());
        auto *sa = c.openSticky("a.md");
        QVERIFY(sa);
        QVERIFY(c.stickyOf("a.md"));
        QCOMPARE(c.registry().noteFor(c.stickyOf("a.md")->token()), QString("a.md"));
        // duplicate open focuses the existing editor: same session, one window
        QCOMPARE(c.openSticky("a.md"), sa);
        QCOMPARE(c.stickies().size(), 1);
        QCOMPARE(c.openNotes().size(), 1);

        // organizer open of a note that lives in a sticky: no second editor
        c.openInOrganizer("a.md");
        QCOMPARE(c.openNotes().size(), 1);
        QVERIFY(c.organizer()->currentSession() == nullptr);

        auto *sb = c.openInOrganizer("b.md");
        QCOMPARE(c.organizerNote(), QString("b.md"));
        typeText(sb, "XY");
        auto *ed = sb->editor();
        QVERIFY(ed->canUndo());
        const int cursor = sb->cursorPosition();
        QVERIFY(c.popOut("b.md"));
        QVERIFY(c.stickyOf("b.md"));
        QVERIFY(!c.organizer()->currentSession());
        QCOMPARE(c.session("b.md")->editor(), ed);                      // same editor object: content, cursor, history move with it
        QCOMPARE(sb->cursorPosition(), cursor);
        QVERIFY(ed->canUndo());
        QVERIFY(ed->parentWidget() && ed->window() == c.stickyOf("b.md"));
        QVERIFY(c.popIn("b.md"));
        QTRY_VERIFY(!c.stickyOf("b.md"));
        QCOMPARE(c.organizerNote(), QString("b.md"));
        QCOMPARE(c.session("b.md")->editor(), ed);
        QVERIFY(ed->canUndo());
        QCOMPARE(sb->cursorPosition(), cursor);

        c.closeNote("b.md");
        QTRY_VERIFY(!c.session("b.md"));                                 // successful close releases editor
        QVERIFY(l.read("b.md").contains("XY"));
        c.closeNote("a.md");
        QTRY_VERIFY(!c.session("a.md"));
        QVERIFY(c.stickies().isEmpty());
        QVERIFY(sessionsMatchWindows(c));
    }

    // D15: opening (in the organizer) a note that already lives in a sticky used to drop the organizer's current
    // note from the window without closing it: a live editor no window showed, kept until quit.
    void organizer_target_in_sticky_does_not_orphan_current_note() {
        Lib l; l.write("a.md", "# A\n"); l.write("b.md", "# B\n");
        AppController c(l.opts());
        c.openSticky("a.md");
        c.openInOrganizer("b.md");
        QVERIFY(sessionsMatchWindows(c));
        c.openInOrganizer("a.md");                       // a is in a sticky: organizer keeps no editor...
        QTRY_VERIFY(!c.session("b.md"));                 // ...and b must be closed, not leaked
        QVERIFY(sessionsMatchWindows(c));
        QCOMPARE(c.openNotes().size(), 1);
        // the same invariant across a mix of re-attach operations
        c.openInOrganizer("b.md"); c.popOut("b.md"); c.popIn("b.md"); c.openInOrganizer("a.md"); c.openSticky("b.md");
        c.newNote(); c.newNote({}, true); c.popOut(c.organizerNote());
        QTest::qWait(50);
        QVERIFY(sessionsMatchWindows(c));
        for (const QString &r : c.openNotes()) c.closeNote(r);
        QTRY_VERIFY(c.openNotes().isEmpty());
    }

    // Closing a popped-out sticky releases its note; 'Pop in here' on the stale organizer panel must still open it.
    void pop_in_after_sticky_closed_opens_note_in_organizer() {
        Lib l; l.write("a.md", "# A\n");
        AppController c(l.opts());
        c.openInOrganizer("a.md");
        QVERIFY(c.popOut("a.md"));
        c.closeNote("a.md");
        QTRY_VERIFY(!c.session("a.md"));
        QVERIFY(c.popIn("a.md"));
        QVERIFY(c.session("a.md"));
        QCOMPARE(c.organizerNote(), QString("a.md"));
        QVERIFY(sessionsMatchWindows(c));
        c.closeNote("a.md");
        QTRY_VERIFY(c.openNotes().isEmpty());
    }

    // Context menu backing action: duplicate works for closed and for open (unsaved-edit) notes.
    void duplicate_note_copies_closed_and_open_notes() {
        Lib l; l.write("a.md", "# A\nbody\n");
        AppController c(l.opts());
        QString err;
        const QString copy = c.duplicateNote("a.md", &err);
        QVERIFY2(!copy.isEmpty(), qPrintable(err));
        QVERIFY(copy != "a.md");
        QFile f(l.notes + "/" + copy);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(), QByteArray("# A\nbody\n"));
        QVERIFY(!c.session(copy));                       // duplicating never opens windows
        c.openSticky("a.md");
        const QString copy2 = c.duplicateNote("a.md", &err);
        QVERIFY(!copy2.isEmpty() && copy2 != copy);
        for (const QString &r : c.openNotes()) c.closeNote(r);
        QTRY_VERIFY(c.openNotes().isEmpty());
    }

    // D13: a session file listing many notes restores at most 30 windows, in batches, rest stay in the file.
    void session_restore_is_capped_and_staggered() {
        Lib l;
        hn::platform::SessionState st;
        for (int i = 0; i < 80; ++i) {
            l.write(QString("n%1.md").arg(i), "# N\n");
            hn::platform::WindowState w; w.noteKey = QString("n%1.md").arg(i); w.geometry = QRect(0, 0, 360, 300); st.windows.push_back(w);
        }
        QDir().mkpath(l.state);
        QString err;
        QVERIFY(hn::platform::saveSession(l.state + "/session.json", st, &err));
        AppController c(l.opts());
        QStringList notices;
        QObject::connect(&c, &AppController::errorOccurred, &c, [&](const QString &m) { notices << m; });
        QVERIFY(c.handleAction(Action::ShowOrganizer));
        QVERIFY(c.stickies().size() < 30);               // first batch only: the event loop gets control back
        QTRY_COMPARE(c.stickies().size(), 30);
        QTest::qWait(100);
        QCOMPARE(c.stickies().size(), 30);               // capped
        QCOMPARE(notices.size(), 1);
        QCOMPARE(c.sessionState().windows.size(), 80);   // the rest remain listed (closed but restorable)
        QVERIFY(sessionsMatchWindows(c));
    }

    void background_loads_nothing() {
        Lib l; l.write("a.md", "# A\n");
        auto o = l.opts(); o.background = true;
        AppController c(o);
        c.start(Action::Background);
        QVERIFY(c.openNotes().isEmpty());
        QVERIFY(!c.hasIndex());          // no body indexing
        QVERIFY(!c.organizer());         // organizer is lazy
        QVERIFY(c.stickies().isEmpty());
        QVERIFY(c.handleAction(Action::Background));
    }

    void session_restore_is_passive() {
        Lib l; l.write("a.md", "# A\n"); l.write("b.md", "# B\n"); l.write("gone.md", "x");
        {
            AppController c(l.opts());
            c.openSticky("a.md"); c.openSticky("b.md"); c.openSticky("gone.md");
            c.flushSessionFile();
        }
        QFile::remove(l.notes + "/gone.md");
        AppController c2(l.opts());
        QVERIFY(c2.stickies().isEmpty());
        QVERIFY(c2.handleAction(Action::ShowOrganizer));
        QCOMPARE(c2.stickies().size(), 2);
        for (auto *w : c2.stickies()) QVERIFY(w->testAttribute(Qt::WA_ShowWithoutActivating));
        QVERIFY(c2.session("a.md") && c2.session("b.md") && !c2.session("gone.md"));
        // background start must not rewrite the saved session
        c2.closeNote("a.md");
        QTRY_VERIFY(!c2.session("a.md"));
    }

    void first_run_folder_choice() {
        QTemporaryDir d;
        ControllerOptions o;
        o.stateDir = d.filePath("s"); o.cacheDir = d.filePath("c"); o.configPath = d.filePath("cfg/config.json");
        o.modsDir = d.filePath("m"); o.useTray = false; o.useHyprland = false;
        const QString chosen = d.filePath("MyNotes");
        QString suggestedSeen;
        o.chooseNotesFolder = [&](const QString &s) { suggestedSeen = s; return chosen; };
        AppController c(o);
        QVERIFY(!QFile::exists(o.configPath));                // never written at load
        QVERIFY(c.handleAction(Action::ShowOrganizer));
        QVERIFY(suggestedSeen.endsWith("Notes/Hyprnotes"));
        QCOMPARE(c.notesRoot(), chosen);
        QVERIFY(QFile::exists(o.configPath));
        hn::theme::Config cfg(o.configPath);
        QCOMPARE(cfg.settings().notesFolder, chosen);
        QVERIFY(cfg.settings().trayEnabled);                  // tray defaults to enabled (desktop design 4)
    }

    void first_run_file_default_after_close_is_rejected_and_retryable() {
        QTemporaryDir d;
        QVERIFY(d.isValid());
        const bool hadHome = qEnvironmentVariableIsSet("HOME");
        const QByteArray oldHome = qgetenv("HOME");
        const bool hadData = qEnvironmentVariableIsSet("XDG_DATA_HOME");
        const QByteArray oldData = qgetenv("XDG_DATA_HOME");
        const bool hadNotes = qEnvironmentVariableIsSet("HN_NOTES_DIR");
        const QByteArray oldNotes = qgetenv("HN_NOTES_DIR");
        const auto restoreEnv = qScopeGuard([&] {
            if (hadHome) qputenv("HOME", oldHome); else qunsetenv("HOME");
            if (hadData) qputenv("XDG_DATA_HOME", oldData); else qunsetenv("XDG_DATA_HOME");
            if (hadNotes) qputenv("HN_NOTES_DIR", oldNotes); else qunsetenv("HN_NOTES_DIR");
        });
        const QString home = d.filePath("home");
        QVERIFY(QDir().mkpath(home + "/Notes"));
        qputenv("HOME", home.toUtf8());
        qputenv("XDG_DATA_HOME", d.filePath("xdg-data").toUtf8());
        qunsetenv("HN_NOTES_DIR");
        QCOMPARE(QDir::homePath(), home);
        const QString defaultFile = home + "/Notes/Hyprnotes";
        QFile file(defaultFile);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("keep"), qint64(4));
        file.close();

        ControllerOptions o;
        o.stateDir = d.filePath("s"); o.cacheDir = d.filePath("c"); o.configPath = d.filePath("cfg/config.json");
        o.modsDir = d.filePath("m"); o.useTray = false; o.useHyprland = false;
        QString nextChoice;
        o.chooseNotesFolder = [&](const QString &) { return nextChoice; }; // empty models Close/default
        AppController c(o);
        const QString originalRoot = c.notesRoot();
        QSignalSpy errors(&c, &AppController::errorOccurred);

        QVERIFY(!c.handleAction(Action::ShowOrganizer));

        QVERIFY(!errors.isEmpty());
        QVERIFY(errors.constFirst().constFirst().toString().contains("directory", Qt::CaseInsensitive));
        QCOMPARE(c.notesRoot(), originalRoot);
        QVERIFY(!QFile::exists(o.configPath));
        QFile unchanged(defaultFile);
        QVERIFY(unchanged.open(QIODevice::ReadOnly));
        QCOMPARE(unchanged.readAll(), QByteArray("keep"));

        nextChoice = d.filePath("new-notes");
        QVERIFY(c.handleAction(Action::ShowOrganizer));
        QCOMPARE(c.notesRoot(), nextChoice);
        hn::theme::Config cfg(o.configPath);
        QCOMPARE(cfg.settings().notesFolder, nextChoice);
    }

    void first_run_relative_folder_persists_absolute_path_for_restart() {
        QTemporaryDir d;
        QVERIFY(d.isValid());
        const QString oldCurrentPath = QDir::currentPath();
        const bool hadHome = qEnvironmentVariableIsSet("HOME");
        const QByteArray oldHome = qgetenv("HOME");
        const bool hadData = qEnvironmentVariableIsSet("XDG_DATA_HOME");
        const QByteArray oldData = qgetenv("XDG_DATA_HOME");
        const bool hadNotes = qEnvironmentVariableIsSet("HN_NOTES_DIR");
        const QByteArray oldNotes = qgetenv("HN_NOTES_DIR");
        const auto restoreEnv = qScopeGuard([&] {
            QDir::setCurrent(oldCurrentPath);
            if (hadHome) qputenv("HOME", oldHome); else qunsetenv("HOME");
            if (hadData) qputenv("XDG_DATA_HOME", oldData); else qunsetenv("XDG_DATA_HOME");
            if (hadNotes) qputenv("HN_NOTES_DIR", oldNotes); else qunsetenv("HN_NOTES_DIR");
        });
        qputenv("HOME", d.filePath("home").toUtf8());
        qputenv("XDG_DATA_HOME", d.filePath("xdg-data").toUtf8());
        qunsetenv("HN_NOTES_DIR");
        const QString working = d.filePath("working");
        QVERIFY(QDir().mkpath(working));
        QVERIFY(QDir::setCurrent(working));
        const QString relative = QFileInfo(d.path()).fileName() + "-relative-notes";
        const QString absolute = QFileInfo(relative).absoluteFilePath();
        ControllerOptions o;
        o.stateDir = d.filePath("s"); o.cacheDir = d.filePath("c"); o.configPath = d.filePath("cfg/config.json");
        o.modsDir = d.filePath("m"); o.useTray = false; o.useHyprland = false;
        int prompts = 0;
        o.chooseNotesFolder = [&](const QString &) { ++prompts; return relative; };

        AppController first(o);
        QVERIFY(first.handleAction(Action::ShowOrganizer));
        QCOMPARE(first.notesRoot(), absolute);
        QCOMPARE(prompts, 1);
        hn::theme::Config saved(o.configPath);
        QCOMPARE(saved.settings().notesFolder, absolute);

        AppController restarted(o);
        QCOMPARE(restarted.notesRoot(), absolute);
        QCOMPARE(restarted.settings().notesFolder, absolute);
        QCOMPARE(prompts, 1);
    }

    void first_run_rejects_file_as_notes_folder() {
        for (Action action : {Action::ShowOrganizer, Action::NewNote}) for (bool nested : {false, true}) {
            QTemporaryDir d;
            ControllerOptions o;
            o.stateDir = d.filePath("s"); o.cacheDir = d.filePath("c"); o.configPath = d.filePath("cfg/config.json");
            o.modsDir = d.filePath("m"); o.useTray = false; o.useHyprland = false;
            const QString filePath = d.filePath("not-a-folder");
            const QString chosen = nested ? filePath + "/child-notes" : filePath;
            QFile file(filePath);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write("keep"), qint64(4));
            file.close();
            QString nextChoice = chosen;
            o.chooseNotesFolder = [&](const QString &) { return nextChoice; };
            AppController c(o);
            const QString originalRoot = c.notesRoot();
            QSignalSpy errors(&c, &AppController::errorOccurred);

            QVERIFY(!c.handleAction(action));

            QVERIFY2(!errors.isEmpty(), "the invalid folder choice must explain how to recover");
            QVERIFY(errors.constFirst().constFirst().toString().contains("directory", Qt::CaseInsensitive));
            QCOMPARE(c.notesRoot(), originalRoot);
            QVERIFY(!QFile::exists(o.configPath));
            QFile unchanged(filePath);
            QVERIFY(unchanged.open(QIODevice::ReadOnly));
            QCOMPARE(unchanged.readAll(), QByteArray("keep"));

            if (action == Action::ShowOrganizer) {
                nextChoice = d.filePath("new-notes");
                QVERIFY(c.handleAction(Action::ShowOrganizer));
                QCOMPARE(c.notesRoot(), nextChoice);
                hn::theme::Config cfg(o.configPath);
                QCOMPARE(cfg.settings().notesFolder, nextChoice);
            }
        }
    }

    void crash_recovery_offer() {
        Lib l; l.write("r.md", "old\n"); l.write("d.md", "keep\n");
        {
            hn::core::NoteRepository r(l.notes, l.state + "/recovery");
            QByteArray disk = "old\n";
            QString err;
            QVERIFY(r.recovery().writePending(r.root(), "r.md", "recovered\n", &disk, 1, &err));
            QByteArray disk2 = "keep\n";
            QVERIFY(r.recovery().writePending(r.root(), "d.md", "dropme\n", &disk2, 1, &err));
        }
        auto o = l.opts();
        int offered = 0;
        o.recoveryPrompt = [&](const QList<hn::core::RecoveryEntry> &e) { offered = int(e.size()); return RecoveryChoice::Restore; };
        {
            AppController c(o);
            QVERIFY(c.handleAction(Action::ShowOrganizer));
            QCOMPARE(offered, 2);
            QVERIFY(c.session("r.md"));
            QTRY_COMPARE(l.read("r.md"), QByteArray("recovered\n"));
            QTRY_VERIFY(c.repo().recoverableDrafts().isEmpty());
        }
        Lib l2; l2.write("d.md", "keep\n");
        {
            hn::core::NoteRepository r(l2.notes, l2.state + "/recovery");
            QByteArray disk = "keep\n"; QString err;
            r.recovery().writePending(r.root(), "d.md", "dropme\n", &disk, 1, &err);
        }
        auto o2 = l2.opts();
        o2.recoveryPrompt = [](const QList<hn::core::RecoveryEntry> &) { return RecoveryChoice::Discard; };
        AppController c2(o2);
        c2.handleAction(Action::ShowOrganizer);
        QCOMPARE(l2.read("d.md"), QByteArray("keep\n"));
        QVERIFY(c2.repo().recoverableDrafts().isEmpty());
    }

    void crash_recovery_offer_preserves_empty_conflict_external() {
        Lib l;
        l.write("conflict.md", "base\n");
        l.write("unrelated.md", "leave this alone\n");
        {
            hn::core::NoteRepository repo(l.notes, l.state + "/recovery");
            const auto snapshot = repo.read("conflict.md");
            QVERIFY(snapshot.ok);
            l.write("conflict.md", QByteArray());

            QSignalSpy conflict(&repo, &hn::core::NoteRepository::conflict);
            repo.save("conflict.md", "local draft\n", snapshot.revision);
            QVERIFY(conflict.wait(5000));
            QCOMPARE(conflict.size(), 1);
            QCOMPARE(conflict.at(0).at(1).toByteArray(), QByteArray());
            const auto drafts = repo.recoverableDrafts();
            QCOMPARE(drafts.size(), 1);
            QVERIFY(drafts.first().externalAvailable);
            QCOMPARE(drafts.first().external, QByteArray());
        }

        auto options = l.opts();
        options.recoveryPrompt = [](const QList<hn::core::RecoveryEntry> &) { return RecoveryChoice::Restore; };
        AppController controller(options);
        QVERIFY(controller.handleAction(Action::ShowOrganizer));
        QVERIFY(controller.session("conflict.md"));
        QTRY_COMPARE_WITH_TIMEOUT(l.read("conflict.md"), QByteArray("local draft\n"), 4000);
        QTRY_VERIFY_WITH_TIMEOUT(controller.repo().recoverableDrafts().isEmpty(), 4000);

        const QByteArray externalCopy = l.read("conflict (external copy).md");
        QVERIFY2(externalCopy != QByteArray("<missing>"), "empty external version was not preserved as a note");
        QCOMPARE(externalCopy, QByteArray());
        QCOMPARE(l.read("unrelated.md"), QByteArray("leave this alone\n"));
    }

    void crash_recovery_missing_external_conflict_payload_blocks_restore() {
        Lib l;
        l.write("conflict.md", "base\n");
        l.write("unrelated.md", "leave this alone\n");
        {
            hn::core::NoteRepository repo(l.notes, l.state + "/recovery");
            const auto snapshot = repo.read("conflict.md");
            QVERIFY(snapshot.ok);
            l.write("conflict.md", "external version\n");

            QSignalSpy conflict(&repo, &hn::core::NoteRepository::conflict);
            repo.save("conflict.md", "local draft\n", snapshot.revision);
            QVERIFY(conflict.wait(5000));
            QCOMPARE(conflict.size(), 1);
            QCOMPARE(conflict.at(0).at(1).toByteArray(), QByteArray("external version\n"));
        }

        const QString unresolved = l.state + "/recovery/unresolved";
        const QStringList entries = QDir(unresolved).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
        QCOMPARE(entries.size(), 1);
        QVERIFY(QFile::remove(unresolved + "/" + entries.first() + "/external"));

        auto options = l.opts();
        options.recoveryPrompt = [](const QList<hn::core::RecoveryEntry> &) { return RecoveryChoice::Restore; };
        AppController controller(options);
        QSignalSpy errors(&controller, &AppController::errorOccurred);
        QVERIFY(controller.handleAction(Action::ShowOrganizer));

        QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 4000);
        QVERIFY(!controller.session("conflict.md"));
        QCOMPARE(l.read("conflict.md"), QByteArray("external version\n"));
        QCOMPARE(l.read("conflict (external copy).md"), QByteArray("<missing>"));
        QCOMPARE(l.read("unrelated.md"), QByteArray("leave this alone\n"));
        const auto drafts = controller.repo().recoverableDrafts();
        QCOMPARE(drafts.size(), 1);
        QCOMPARE(drafts.first().local, QByteArray("local draft\n"));
        QVERIFY(drafts.first().conflict);
        QVERIFY(!drafts.first().externalAvailable);
    }

    void crash_recovery_copy_creation_failure_preserves_draft() {
        Lib l;
        l.write("folder/conflict.md", "base\n");
        l.write("folder/unrelated.md", "leave this alone\n");
        {
            hn::core::NoteRepository repo(l.notes, l.state + "/recovery");
            const auto snapshot = repo.read("folder/conflict.md");
            QVERIFY(snapshot.ok);
            l.write("folder/conflict.md", "external version\n");

            QSignalSpy conflict(&repo, &hn::core::NoteRepository::conflict);
            repo.save("folder/conflict.md", "local draft\n", snapshot.revision);
            QVERIFY(conflict.wait(5000));
            QCOMPARE(conflict.size(), 1);
        }

        const QString folder = l.notes + "/folder";
        const auto originalPermissions = QFile::permissions(folder);
        auto restorePermissions = qScopeGuard([&] { QFile::setPermissions(folder, originalPermissions); });
        QVERIFY(QFile::setPermissions(folder, QFile::ReadOwner | QFile::ExeOwner));

        auto options = l.opts();
        options.recoveryPrompt = [](const QList<hn::core::RecoveryEntry> &) { return RecoveryChoice::Restore; };
        AppController controller(options);
        QSignalSpy errors(&controller, &AppController::errorOccurred);
        QVERIFY(controller.handleAction(Action::ShowOrganizer));

        if (auto *session = controller.session("folder/conflict.md"))
            QTRY_COMPARE_WITH_TIMEOUT(session->state(), NoteSession::State::Failed, 4000);
        QVERIFY(QFile::setPermissions(folder, originalPermissions));
        QTest::qWait(100);

        QTRY_COMPARE_WITH_TIMEOUT(errors.size(), 1, 4000);
        QVERIFY(!controller.session("folder/conflict.md"));
        QCOMPARE(l.read("folder/conflict.md"), QByteArray("external version\n"));
        QCOMPARE(l.read("folder/conflict (external copy).md"), QByteArray("<missing>"));
        QCOMPARE(l.read("folder/unrelated.md"), QByteArray("leave this alone\n"));
        const auto drafts = controller.repo().recoverableDrafts();
        QCOMPARE(drafts.size(), 1);
        QCOMPARE(drafts.first().local, QByteArray("local draft\n"));
        QVERIFY(drafts.first().conflict);
        QVERIFY(drafts.first().externalAvailable);
    }

    void residency_without_usable_tray_exits_on_last_close() {
        Lib l; l.write("a.md", "# A\n");
        AppController c(l.opts());
        c.setTrayUsableOverride(false);
        QSignalSpy exitSpy(&c, &AppController::exitRequested);
        c.showOrganizer();
        c.openSticky("a.md");
        c.organizer()->close();                        // organizer closes normally, sticky survives
        QTRY_VERIFY(!c.organizer());
        QCOMPARE(exitSpy.count(), 0);
        QVERIFY(c.session("a.md"));
        c.stickyOf("a.md")->close();                   // last window
        QTRY_COMPARE(exitSpy.count(), 1);
    }

    void residency_with_tray_hides_organizer_and_keeps_editor() {
        Lib l; l.write("a.md", "# A\n");
        AppController c(l.opts());
        c.setTrayUsableOverride(true);
        QSignalSpy exitSpy(&c, &AppController::exitRequested);
        c.showOrganizer();
        auto *s = c.openInOrganizer("a.md");
        typeText(s, "kept");
        const int cur = s->cursorPosition();
        c.organizer()->close();
        QVERIFY(c.organizer());
        QVERIFY(!c.organizer()->isVisible());
        QCOMPARE(c.organizer()->currentSession(), s);   // hidden organizer keeps its editor, cursor and history
        QCOMPARE(s->cursorPosition(), cur);
        QVERIFY(s->editor()->canUndo());
        QCOMPARE(exitSpy.count(), 0);
        c.showOrganizer();
        QVERIFY(c.organizer()->isVisible());
    }

    void switching_organizer_notes_saves_and_releases_previous() {
        Lib l; l.write("a.md", "# A\n"); l.write("b.md", "# B\n");
        AppController c(l.opts());
        auto *a = c.openInOrganizer("a.md");
        typeText(a, "Z");
        c.openInOrganizer("b.md");
        QTRY_VERIFY(!c.session("a.md"));
        QVERIFY(l.read("a.md").contains("Z"));
        QCOMPARE(c.organizerNote(), QString("b.md"));
    }

    void rename_delete_color_tags() {
        Lib l; l.write("a.md", "# A\n\nhello #old\n");
        AppController c(l.opts());
        auto *s = c.openInOrganizer("a.md");
        QString err;
        QVERIFY2(c.renameNote("a.md", "Alpha", &err), qPrintable(err));
        QCOMPARE(s->rel(), QString("Alpha.md"));
        QVERIFY(QFile::exists(l.notes + "/Alpha.md"));
        c.setNoteColor("Alpha.md", 3);
        QCOMPARE(c.noteColor("Alpha.md"), 3);
        QVERIFY(c.editTags("Alpha.md", {"new", "other"}));       // old removed, two added
        const QString md = QString::fromUtf8(s->editor()->toMarkdownBytes());
        QVERIFY(md.contains("#new") && md.contains("#other") && !md.contains("#old"));
        QVERIFY(s->editor()->undo());                            // one step restores the tag edit
        QVERIFY(QString::fromUtf8(s->editor()->toMarkdownBytes()).contains("#old"));
        QVERIFY(c.deleteNote("Alpha.md", &err));
        QVERIFY(!QFile::exists(l.notes + "/Alpha.md"));
        QVERIFY(!c.session("Alpha.md"));
    }

    void sticky_identity_is_set_before_show() {
        Lib l; l.write("a.md", "# A\n");
        AppController c(l.opts());
        c.openSticky("a.md");
        auto *w = c.stickyOf("a.md");
        QCOMPARE(w->property("hn.role").toString(), QString("hyprnotes-sticky"));
        QCOMPARE(w->objectName(), w->token());
        QCOMPARE(w->minimumSize(), QSize(260, 180));
        QVERIFY(w->windowFlags() & Qt::FramelessWindowHint);
        QCOMPARE(w->header()->height(), 32);
        QVERIFY(!c.quitting());
    }
};

int main(int argc, char **argv) {
    if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    ControllerTest t;
    return QTest::qExec(&t, argc, argv);
}
#include "app_controller_test.moc"
